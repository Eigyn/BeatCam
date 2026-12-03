#include "Studio.hpp"

#include <algorithm>
#include <cmath>
#include <exception>
#include <format>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
#include <dlfcn.h>

#include "CameraStore.hpp"
#include "CullingMask.hpp"
#include "GlobalNamespace/BeatmapCallbacksController.hpp"
#include "GlobalNamespace/BeatmapCallbacksUpdater.hpp"
#include "GlobalNamespace/BeatmapData.hpp"
#include "GlobalNamespace/BeatmapDataItem.hpp"
#include "GlobalNamespace/BeatmapEventData.hpp"
#include "GlobalNamespace/BeatmapKey.hpp"
#include "GlobalNamespace/BeatmapLevel.hpp"
#include "GlobalNamespace/BeatmapLevelExtensions.hpp"
#include "GlobalNamespace/BeatmapLevelSO.hpp"
#include "GlobalNamespace/CoreGameHUDController.hpp"
#include "GlobalNamespace/DefaultEnvironmentEventsFactory.hpp"
#include "GlobalNamespace/EnvironmentInfoSO.hpp"
#include "GlobalNamespace/EnvironmentsListModel.hpp"
#include "GlobalNamespace/FadeInOutController.hpp"
#include "GlobalNamespace/GameScenesManager.hpp"
#include "GlobalNamespace/MenuEnvironmentManager.hpp"
#include "GlobalNamespace/MenuTransitionsHelper.hpp"
#include "GlobalNamespace/OverrideEnvironmentSettings.hpp"
#include "GlobalNamespace/PlayerData.hpp"
#include "GlobalNamespace/PlayerDataModel.hpp"
#include "GlobalNamespace/RecordingToolManager.hpp"
#include "GlobalNamespace/SimpleLevelStarter.hpp"
#include "GlobalNamespace/SongPreviewPlayer.hpp"
#include "GlobalNamespace/StandardLevelScenesTransitionSetupDataSO.hpp"
#include "GlobalNamespace/VRController.hpp"
#include "HMUI/ViewController.hpp"
#include "MovementScript.hpp"
#include "Settings.hpp"
#include "SpectatorCamera.hpp"
#include "System/Action.hpp"
#include "System/Action_1.hpp"
#include "System/Collections/Generic/LinkedListNode_1.hpp"
#include "System/Collections/Generic/LinkedList_1.hpp"
#include "System/Nullable_1.hpp"
#include "TMPro/TextMeshProUGUI.hpp"
#include "UiKit.hpp"
#include "UnityEngine/AddressableAssets/AssetReferenceT_1.hpp"
#include "UnityEngine/Camera.hpp"
#include "UnityEngine/Canvas.hpp"
#include "UnityEngine/Collider.hpp"
#include "UnityEngine/EventSystems/EventSystem.hpp"
#include "UnityEngine/EventSystems/IPointerDownHandler.hpp"
#include "UnityEngine/EventSystems/IPointerUpHandler.hpp"
#include "UnityEngine/EventSystems/PointerEventData.hpp"
#include "UnityEngine/EventSystems/RaycastResult.hpp"
#include "UnityEngine/Events/UnityAction.hpp"
#include "UnityEngine/GameObject.hpp"
#include "UnityEngine/HideFlags.hpp"
#include "UnityEngine/LineRenderer.hpp"
#include "UnityEngine/Material.hpp"
#include "UnityEngine/PrimitiveType.hpp"
#include "UnityEngine/RenderMode.hpp"
#include "UnityEngine/Renderer.hpp"
#include "UnityEngine/RectTransformUtility.hpp"
#include "UnityEngine/ResourceManagement/AsyncOperations/AsyncOperationHandle_1.hpp"
#include "UnityEngine/Resources.hpp"
#include "UnityEngine/Time.hpp"
#include "UnityEngine/Transform.hpp"
#include "UnityEngine/UI/Image.hpp"
#include "VRUIControls/VRInputModule.hpp"
#include "VRUIControls/VRPointer.hpp"
#include "WorldCamGizmo.hpp"
#include "Zenject/DiContainer.hpp"
#include "bsml/shared/BSML.hpp"
#include "bsml/shared/BSML/Components/Keyboard/ModalKeyboard.hpp"
#include "bsml/shared/BSML/Components/ModalView.hpp"
#include "bsml/shared/BSML/Components/Settings/IncrementSetting.hpp"
#include "bsml/shared/BSML/Components/Settings/ToggleSetting.hpp"
#include "bsml/shared/Helpers/creation.hpp"
#include "bsml/shared/Helpers/getters.hpp"
#include "bsml/shared/Helpers/utilities.hpp"
#include "custom-types/shared/delegate.hpp"
#include "custom-types/shared/macros.hpp"
#include "logging.hpp"
#include "scotland2/shared/loader.hpp"

DECLARE_CLASS_CODEGEN(BeatCam, StudioView, HMUI::ViewController) {
    DECLARE_INSTANCE_METHOD(void, LateUpdate);
};

DECLARE_CLASS_CODEGEN(BeatCam, StudioFlow, HMUI::FlowCoordinator) {
    DECLARE_OVERRIDE_METHOD_MATCH(void, DidActivate, &HMUI::FlowCoordinator::DidActivate, bool firstActivation, bool addedToHierarchy,
                                  bool screenSystemEnabling);
    DECLARE_OVERRIDE_METHOD_MATCH(void, BackButtonWasPressed, &HMUI::FlowCoordinator::BackButtonWasPressed,
                                  HMUI::ViewController* topViewController);
    DECLARE_INSTANCE_FIELD(BeatCam::StudioView*, view);
    DECLARE_INSTANCE_FIELD(HMUI::ViewController*, left);
    DECLARE_INSTANCE_FIELD(HMUI::ViewController*, right);
};

DECLARE_CLASS_CODEGEN_INTERFACES(BeatCam, StudioTimeline, UnityEngine::MonoBehaviour,
                                UnityEngine::EventSystems::IPointerDownHandler*, UnityEngine::EventSystems::IPointerUpHandler*,
                                UnityEngine::EventSystems::IEventSystemHandler*) {
    DECLARE_OVERRIDE_METHOD_MATCH(void, OnPointerDown, &UnityEngine::EventSystems::IPointerDownHandler::OnPointerDown,
                                  UnityEngine::EventSystems::PointerEventData* eventData);
    DECLARE_OVERRIDE_METHOD_MATCH(void, OnPointerUp, &UnityEngine::EventSystems::IPointerUpHandler::OnPointerUp,
                                  UnityEngine::EventSystems::PointerEventData* eventData);
    DECLARE_INSTANCE_METHOD(void, OnDisable);
    DECLARE_INSTANCE_METHOD(void, OnApplicationFocus, bool focused);
    DECLARE_INSTANCE_FIELD(UnityEngine::RectTransform*, track);
    DECLARE_INSTANCE_FIELD(UnityEngine::RectTransform*, fill);
    DECLARE_INSTANCE_FIELD(UnityEngine::RectTransform*, handle);
    DECLARE_INSTANCE_FIELD(UnityEngine::EventSystems::PointerEventData*, capturedEvent);
    DECLARE_INSTANCE_FIELD(GlobalNamespace::VRController*, controller);
    DECLARE_INSTANCE_FIELD(float, length);
    DECLARE_INSTANCE_FIELD(float, projectionOffset);

    void SetTime(float time);
    void UpdateScrub();
};

DEFINE_TYPE(BeatCam, StudioView);
DEFINE_TYPE(BeatCam, StudioFlow);
DEFINE_TYPE(BeatCam, StudioTimeline);

using namespace GlobalNamespace;
using namespace UnityEngine;

// The scene switch follows the technique of Qounters++ (Metalit, no license: no code reused):
// push the level's scenes over the menu, keep the level's gameplay off and bring the menu back
// inside the environment, then pop the scenes to leave. The screens follow the design of Eigyn's
// Camera2+ studio (script list, keyframe list, keyframe details).
namespace BeatCam::Studio {
    using namespace Ui;

    namespace {
        enum class State { Closed, Opening, Open, Closing };
        State state = State::Closed;
        SafePtrUnity<SimpleLevelStarter> starter;
        // A copy of the game's setup data, so the game's level-finished handlers never see the studio.
        SafePtrUnity<StandardLevelScenesTransitionSetupDataSO> setupData;
        SafePtrUnity<HMUI::FlowCoordinator> parent;
        SafePtrUnity<StudioFlow> flow;
        SafePtrUnity<MenuEnvironmentManager> menuEnvironment;
        SafePtrUnity<GameObject> menuFloor;
        SafePtrUnity<EventSystems::EventSystem> menuEvents;
        std::function<void()> onExit;

        // Level objects that stay on (Qounters++ keeps the same ones): the rest of StandardGameplay
        // is the song, notes, HUD, pause menu and the level's own player rig.
        std::set<std::string> const kKeep{"GameplayData", "BaseGameEffects", "InteropSabersManager", "GameplaySabersManager",
                                          "GameplayDriversManager"};

        // A camera's own FOV when no keyframe sets one (Camera2's default).
        constexpr float kDefaultFov = 90;
        // Camera2 needs at least two keyframes in a script.
        constexpr size_t kMinFrames = 2;
        Color const kHighlight(0, .75f, 1, 1);

        template <typename F>
        bool Guard(char const* what, F&& f) {
            try {
                f();
                return true;
            } catch (std::exception const& e) {
                ERROR("{}: {}", what, e.what());
            } catch (...) {
                ERROR("{}: unknown error", what);
            }
            return false;
        }

        // ---- The studio's screens and the open script ----

        struct MarkerLabel {
            SafePtrUnity<Transform> root;  // a world canvas, turned toward the head
            SafePtrUnity<TMPro::TextMeshProUGUI> text;
        };

        struct Workspace {
            SafePtrUnity<HMUI::ViewController> center, left, right;
            SafePtrUnity<GameObject> centerPanel, leftPanel, rightPanel, previewPanel;
            SafePtrUnity<HMUI::CurvedTextMeshPro> statusText, timeText;
            SafePtrUnity<TMPro::TextMeshProUGUI> playLabel;
            SafePtrUnity<StudioTimeline> timeline;
            SafePtrUnity<BSML::ModalView> modal;
            SafePtrUnity<BSML::ModalKeyboard> keyboard;  // Rename's
            int keyboardFrame = 0;                        // the frame it was built in
            bool showKeyboard = false;
            bool rebuildCenter = true, rebuildLeft = true, rebuildRight = true;
            bool previewOpen = false;
            std::string status;

            std::map<std::string, std::optional<MovementScript>> scripts;
            std::vector<CameraConfig> cameras;
            std::string selected;    // the highlighted script
            MovementScript script;   // its contents, as saved; no frames if unreadable
            bool editing = false;    // the script is open in the editor
            int frame = 0;           // the selected keyframe
            float time = 0;          // the playhead
            bool playing = false;

            // In the world while a script is open: a grabbable camera per keyframe, its number,
            // the path the script takes and a dot at the playhead.
            std::vector<std::unique_ptr<WorldCamGizmo>> markers;
            std::vector<std::unique_ptr<MarkerLabel>> labels;  // boxed: edits move them, and SafePtrUnity can't be reassigned
            SafePtrUnity<LineRenderer> path;
            SafePtrUnity<GameObject> dot;
            SafePtrUnity<Material> pathMaterial, dotMaterial;
            int dragging = -1;  // the marker being moved
        };
        Workspace work;

        Vector3 Vec(float const (&v)[3]) { return Vector3(v[0], v[1], v[2]); }
        Pose FramePose(MovementFrame const& f) { return Pose(Vec(f.position), Quaternion::Euler(f.rotation[0], f.rotation[1], f.rotation[2])); }

        void SetFramePose(MovementFrame& f, Pose pose) {
            auto const e = pose.rotation.get_eulerAngles();
            float const position[]{pose.position.x, pose.position.y, pose.position.z}, rotation[]{e.x, e.y, e.z};
            std::ranges::copy(position, f.position);
            std::ranges::copy(rotation, f.rotation);
        }

        // The FOV in effect at frame i: the last keyframe up to it that sets one.
        float FrameFov(MovementScript const& s, int i) {
            for (; i >= 0; --i)
                if (s.frames[i].fov > 0) return s.frames[i].fov;
            return kDefaultFov;
        }

        // The pose and FOV at a time, interpolated as SpectatorCamera plays the script (from origin).
        std::pair<Pose, float> PoseAt(MovementScript const& s, float time) {
            auto const p = ScriptPointAt(s, time);
            auto const& from = s.frames[p.from];
            auto const& to = s.frames[p.to];
            auto const a = FramePose(from), b = FramePose(to);
            float const fromFov = FrameFov(s, p.from);
            return {Pose(Vector3::LerpUnclamped(a.position, b.position, p.progress), Quaternion::Lerp(a.rotation, b.rotation, p.progress)),
                    to.fov > 0 ? fromFov + (to.fov - fromFov) * p.progress : fromFov};
        }

        std::string ScriptSummary(std::optional<MovementScript> const& s) {
            if (!s) return "can't be read";
            return std::format("{} keyframes · {:.1f} s{}{}", s->frames.size(), s->duration, s->loop ? " · loops" : "",
                               s->syncToSong ? " · song-synced" : "");
        }

        std::string FrameSummary(MovementScript const& s, int i) {
            auto const& f = s.frames[i];
            auto text = std::format("Keyframe {}  ·  {:.1f} s", i + 1, f.duration);
            if (f.holdTime > 0) text += std::format(" + {:.1f} s hold", f.holdTime);
            if (f.eased) text += " · Eased";
            if (f.fov > 0) text += std::format(" · FOV {:.0f}", f.fov);
            return text;
        }

        std::string Trim(StringW text) {
            if (!text) return {};
            auto const s = static_cast<std::string>(text);
            auto const start = s.find_first_not_of(' ');
            return start == std::string::npos ? std::string{} : s.substr(start, s.find_last_not_of(' ') - start + 1);
        }

        char const* NameError(CameraNameStatus status) {
            switch (status) {
                case CameraNameStatus::Available: return "";
                case CameraNameStatus::Invalid: return "Use a shorter name without filename symbols or a trailing period.";
                case CameraNameStatus::InUse: return "A script with that name already exists.";
                case CameraNameStatus::Unavailable: return "The script folder could not be accessed.";
            }
            return "";
        }

        void Report(std::string message) {
            work.status = std::move(message);
            if (work.statusText) work.statusText->set_text(work.status);
        }

        void ShowTitle() {
            if (flow) flow->SetTitle(work.editing ? "Studio | " + work.selected : "Movement Script Studio", HMUI::ViewController::AnimationType::None);
        }

        void SetPlayLabel() {
            if (work.playLabel) work.playLabel->set_text(work.playing ? "Pause" : "Play");
        }

        // ---- World: keyframe markers, path and playhead ----

        void ClearWorld() {
            work.markers.clear();  // their numbers are children of the handles
            work.labels.clear();
            if (work.path) Object::Destroy(work.path->get_gameObject());
            if (work.dot) Object::Destroy(work.dot.ptr());
            for (auto* material : {&work.pathMaterial, &work.dotMaterial})
                if (*material) Object::Destroy(material->ptr());
            work.path.clear();
            work.dot.clear();
            work.pathMaterial.clear();
            work.dotMaterial.clear();
            work.dragging = -1;
        }

        RectTransform* HmdRect(char const* name, Transform* parent) {
            auto go = GameObject::New_ctor(name, ArrayW<System::Type*>({static_cast<System::Type*>(csTypeOf(RectTransform*))}));
            go->set_layer(Layer::HmdOnly);
            auto rect = go->GetComponent<RectTransform*>();
            rect->SetParent(parent, false);
            return rect;
        }

        MarkerLabel NewMarkerLabel(Transform* marker) {
            auto canvas = HmdRect("BeatCam Keyframe Number", marker);
            canvas->get_gameObject()->AddComponent<Canvas*>()->set_renderMode(RenderMode::WorldSpace);
            canvas->set_localPosition(Vector3(0, .22f, -.1f));
            canvas->set_localScale(Vector3(.01f, .01f, .01f));
            canvas->set_sizeDelta(Vector2(24, 14));
            auto textRect = HmdRect("BeatCam Keyframe Number Text", canvas);
            Place(textRect, 0, 0, 1, 1);
            auto text = textRect->get_gameObject()->AddComponent<TMPro::TextMeshProUGUI*>();
            text->set_font(BSML::Helpers::GetMainTextFont());
            text->set_fontSharedMaterial(BSML::Helpers::GetMainUIFontMaterial());
            text->set_fontSize(11);
            text->set_alignment(TMPro::TextAlignmentOptions::Center);
            text->set_raycastTarget(false);
            return {canvas, text};
        }

        void UpdateLabels() {
            for (size_t i = 0; i < work.labels.size(); ++i) {
                auto& label = *work.labels[i];
                if (!label.text) continue;
                label.text->set_text(std::to_string(i + 1));
                label.text->set_color(int(i) == work.frame ? kHighlight : Color(1, 1, 1, 1));
            }
        }

        void RefreshWorld() {
            auto const& s = work.script;
            for (size_t i = 0; i < work.markers.size() && i < s.frames.size(); ++i) work.markers[i]->SetPose(FramePose(s.frames[i]));
            UpdateLabels();
            if (!work.path || s.frames.empty()) return;
            // Sampled as playback moves, so eased moves and a looping start show as they will play.
            std::vector<Vector3> points;
            if (s.duration > 0) {
                // Clamped before it becomes an int: a long imported timeline times 20 is past an int's range.
                int const samples = int(std::clamp(s.duration * 20, 2.0f, 600.0f));
                for (int k = 0; k <= samples; ++k) points.push_back(PoseAt(s, s.duration * (float(k) / float(samples))).first.position);
            } else {
                for (auto const& f : s.frames) points.push_back(Vec(f.position));
            }
            ArrayW<Vector3> array(il2cpp_array_size_t(points.size()));
            for (size_t k = 0; k < points.size(); ++k) array[k] = points[k];
            work.path->set_positionCount(int(points.size()));
            work.path->SetPositions(array);
        }

        // A keyframe's grabbable camera and its number. Edits add, remove and reorder them one at a time,
        // as each one costs objects, materials and a canvas to build.
        void AddMarker(size_t at) {
            if (!work.editing || at > work.markers.size() || at >= work.script.frames.size()) return;
            auto const& marker = *work.markers.insert(work.markers.begin() + at, std::make_unique<WorldCamGizmo>(FramePose(work.script.frames[at])));
            work.labels.insert(work.labels.begin() + at, std::make_unique<MarkerLabel>(NewMarkerLabel(marker->Root())));
        }

        void RemoveMarker(size_t at) {
            if (at >= work.markers.size()) return;
            work.markers.erase(work.markers.begin() + at);  // its number goes with it
            work.labels.erase(work.labels.begin() + at);
        }

        void SwapMarkers(size_t a, size_t b) {
            if (std::max(a, b) >= work.markers.size()) return;
            std::swap(work.markers[a], work.markers[b]);
            std::swap(work.labels[a], work.labels[b]);
        }

        void BuildWorld() {
            ClearWorld();
            if (!work.editing) return;
            for (size_t i = 0; i < work.script.frames.size(); ++i) AddMarker(i);
            auto line = GameObject::New_ctor("BeatCam Script Path");
            line->set_layer(Layer::HmdOnly);
            work.path = line->AddComponent<LineRenderer*>();
            work.pathMaterial = GlowingMaterial(Color(0, .75f, 1, 0));
            if (work.pathMaterial) work.path->set_sharedMaterial(work.pathMaterial.ptr());
            work.path->set_useWorldSpace(true);
            work.path->set_widthMultiplier(.012f);
            auto dot = GameObject::CreatePrimitive(PrimitiveType::Sphere);
            dot->set_name("BeatCam Script Playhead");
            dot->set_layer(Layer::HmdOnly);
            if (auto collider = dot->GetComponent<Collider*>()) Object::DestroyImmediate(collider);
            dot->get_transform()->set_localScale(Vector3(.06f, .06f, .06f));
            work.dotMaterial = GlowingMaterial(Color(1, .8f, .2f, 0));
            if (work.dotMaterial) dot->GetComponent<Renderer*>()->set_sharedMaterial(work.dotMaterial.ptr());
            work.dot = dot;
            RefreshWorld();
        }

        // ---- Script edits ----

        // Writes the open script after an edit. False (reported) when it could not be saved.
        bool Save() {
            RetimeMovementScript(work.script);
            work.time = std::clamp(work.time, 0.0f, std::max(0.0f, work.script.duration));
            work.frame = std::clamp(work.frame, 0, std::max(0, int(work.script.frames.size()) - 1));
            if (!SaveMovementScript(work.selected, work.script)) {
                Report("The script could not be saved. See BeatCam.log.");
                return false;
            }
            work.scripts[work.selected] = work.script;
            Report("");
            return true;
        }

        // The keyframe list's summaries and the timeline show durations, holds, easing and FOV.
        void TimingChanged() {
            Save();
            RefreshWorld();
            work.rebuildCenter = work.rebuildLeft = true;
        }

        // After the markers followed the edit (AddMarker, RemoveMarker, SwapMarkers).
        bool FramesChanged() {
            bool const saved = Save();
            RefreshWorld();
            work.rebuildCenter = work.rebuildLeft = work.rebuildRight = true;
            return saved;
        }

        void SelectFrame(int i) {
            if (i < 0 || size_t(i) >= work.script.frames.size()) return;
            work.frame = i;
            work.time = work.script.frames[i].transitionEndTime;  // the moment the script reaches it
            work.playing = false;
            UpdateLabels();
            work.rebuildCenter = work.rebuildLeft = work.rebuildRight = true;
        }

        void MoveFrame(int step) {
            auto& frames = work.script.frames;
            int const to = work.frame + step;
            if (to < 0 || size_t(to) >= frames.size()) return;
            std::swap(frames[work.frame], frames[to]);
            SwapMarkers(work.frame, to);
            work.frame = to;
            FramesChanged();
        }

        void RemoveFrame() {
            auto& frames = work.script.frames;
            if (frames.size() <= kMinFrames) {
                Report("A script needs at least two keyframes.");
                return;
            }
            frames.erase(frames.begin() + work.frame);
            RemoveMarker(work.frame);
            FramesChanged();
            SelectFrame(std::min(work.frame, int(frames.size()) - 1));
        }

        // A copy of the selected keyframe, 60 cm to its right, so its camera can be grabbed apart from it.
        void AddFrame() {
            auto& frames = work.script.frames;
            if (frames.empty()) return;
            auto frame = frames[work.frame];
            auto const pose = FramePose(frame);
            SetFramePose(frame, Pose(Vector3::op_Addition(pose.position, Quaternion::op_Multiply(pose.rotation, Vector3(.6f, 0, 0))), pose.rotation));
            if (frame.duration <= 0) frame.duration = 2;
            frames.insert(frames.begin() + work.frame + 1, frame);
            work.frame++;
            AddMarker(work.frame);
            bool const saved = FramesChanged();
            SelectFrame(work.frame);
            if (saved) Report("Keyframe added. Grab its camera to move it.");
        }

        // ---- Scripts ----

        void LoadFiles() {
            work.scripts = LoadMovementScripts();
            work.cameras = LoadCameraSetup().cameras;
        }

        void SelectScript(std::string const& name) {
            auto it = work.scripts.find(name);
            work.selected = it == work.scripts.end() ? (work.scripts.empty() ? "" : work.scripts.begin()->first) : name;
            it = work.scripts.find(work.selected);
            work.script = it != work.scripts.end() && it->second ? *it->second : MovementScript{};
            work.frame = 0;
            work.time = 0;
            work.playing = false;
            work.rebuildCenter = work.rebuildLeft = work.rebuildRight = true;
        }

        void OpenEditor() {
            if (work.script.frames.empty()) {
                Report("This script can't be read, so it can't be edited.");
                return;
            }
            work.editing = true;
            BuildWorld();
            SelectFrame(0);
            ShowTitle();
            Report("Grab a numbered camera to move its keyframe.");
        }

        void CloseEditor() {
            work.editing = false;
            ClearWorld();
            work.rebuildCenter = work.rebuildLeft = work.rebuildRight = true;
            ShowTitle();
            Report("");
        }

        // A shown modal moves out of its panel and dims its screen until hidden, so it is hidden
        // before it goes: removing the panel alone left it over the screen.
        void RemoveModal(BSML::ModalView* modal) {
            auto go = modal->get_gameObject();
            if (go->get_activeSelf()) modal->HMUI::ModalView::Hide(false, nullptr);
            Object::Destroy(go);
        }

        void RemoveDialog() {
            if (work.modal) RemoveModal(work.modal.ptr());
            work.modal.clear();
        }

        // Every modal, when the center screen is rebuilt or the studio closes.
        void RemoveModals() {
            RemoveDialog();
            if (work.keyboard && work.keyboard->modalView) RemoveModal(work.keyboard->modalView);
            work.keyboard.clear();
            work.showKeyboard = false;
        }

        void CreateScript() {
            auto name = CreateMovementScript();
            if (!name) {
                Report("A new script could not be created. See BeatCam.log.");
                return;
            }
            LoadFiles();
            SelectScript(*name);
            OpenEditor();
        }

        void CloneScript() {
            auto copy = CloneMovementScript(work.selected);
            if (!copy) {
                Report("The script could not be cloned. See BeatCam.log.");
                return;
            }
            LoadFiles();
            SelectScript(*copy);
            Report("Cloned as " + *copy + ".");
        }

        void RenameScript() {
            if (!work.keyboard && work.centerPanel) {
                auto root = work.centerPanel->get_transform();
                BSML::parse_and_construct("<modal-keyboard/>", root);
                work.keyboard = root->GetComponentInChildren<BSML::ModalKeyboard*>(true);
                if (work.keyboard && work.keyboard->modalView) work.keyboard->modalView->dismissOnBlockerClicked = true;
                work.keyboardFrame = Time::get_frameCount();
            }
            auto keyboard = work.keyboard ? work.keyboard.ptr() : nullptr;
            if (!keyboard) return;
            work.showKeyboard = true;
            keyboard->onEnter = [old = work.selected](StringW text) {
                auto const name = Trim(text);
                if (name.empty() || name == old) return;
                if (auto const status = CheckScriptName(name); status != CameraNameStatus::Available) {
                    Report(NameError(status));
                    return;
                }
                if (!RenameMovementScript(old, name)) {
                    Report("The script could not be renamed. See BeatCam.log.");
                    return;
                }
                LoadFiles();
                SelectScript(name);
                Report("Renamed to " + name + ". Cameras using it follow.");
            };
        }

        // Rename's keyboard is shown a frame after it is built: BSML removes the game's key component
        // at the end of that frame, and a keyboard shown before then shows "q" on every key.
        void ShowKeyboardWhenReady() {
            if (!work.showKeyboard || !work.keyboard || Time::get_frameCount() <= work.keyboardFrame) return;
            work.showKeyboard = false;
            work.keyboard->modalView->Show();
            work.keyboard->SetText(work.selected);
            Settings::MoveCanvasesToUI(work.center.ptr());
        }

        void DeleteScript() {
            RemoveDialog();
            work.modal = BSML::Lite::CreateModal(work.center->get_transform(), Vector2(0, 0), Vector2(90, 32), nullptr);
            auto root = work.modal->get_transform();
            Label(root, "Delete " + work.selected + "?", 4, .05f, .62f, .95f, .92f);
            Label(root, "Cameras using it stop using it.", 3, .05f, .42f, .95f, .6f);
            Button(root, "Cancel", .12f, .1f, .46f, .36f, [] { RemoveDialog(); });
            Button(root, "Delete", .54f, .1f, .88f, .36f, [] {
                auto const name = work.selected;
                RemoveDialog();
                if (!DeleteMovementScript(name)) {
                    Report("The script could not be deleted. See BeatCam.log.");
                    return;
                }
                LoadFiles();
                SelectScript("");
                Report("Deleted " + name + ".");
            });
            work.modal->Show();
            Settings::MoveCanvasesToUI(work.center.ptr());
        }

        void Assign(std::string const& camera, bool on) {
            auto const name = work.selected;
            auto updated = UpdateCamera(camera, [&](CameraConfig& c) {
                std::erase(c.movement.scripts, name);
                if (on) c.movement.scripts.push_back(name);
            });
            if (!updated) {
                Report("The camera could not be saved.");
                work.rebuildRight = true;
                return;
            }
            auto it = std::ranges::find(work.cameras, camera, &CameraConfig::name);
            if (it != work.cameras.end()) *it = *updated;
            Report("");
        }

        // The open script's own settings, in a window that closes when the pointer clicks outside it
        // (the size of the settings' Rename camera dialog).
        void MoreSettings() {
            RemoveDialog();
            work.modal = BSML::Lite::CreateModal(work.center->get_transform(), Vector2(0, 0), Vector2(94, 43), nullptr, true);
            auto root = work.modal->get_transform();
            Label(root, "More Settings", 4, .05f, .8f, .95f, .97f);
            auto rows = BSML::Lite::CreateVerticalLayoutGroup(root);
            Place(rows->get_transform().cast<RectTransform>(), .06f, .04f, .94f, .8f);
            if (auto fitter = rows->GetComponent<UI::ContentSizeFitter*>()) fitter->set_enabled(false);
            rows->set_childControlHeight(true);
            rows->set_childForceExpandHeight(false);
            rows->set_childControlWidth(true);
            rows->set_childForceExpandWidth(true);
            rows->set_spacing(0);
            // Each explained in a line under it: hover hints draw behind a modal.
            auto note = [&](StringW text) {
                auto line = BSML::Lite::CreateText(rows, text, TMPro::FontStyles::Normal, 2.6f);
                line->set_color(Color(1, 1, 1, .6f));
                line->get_gameObject()->AddComponent<UI::LayoutElement*>()->set_preferredHeight(4);
            };
            BSML::Lite::CreateToggle(rows, "Loop", work.script.loop, [](bool on) {
                work.script.loop = on;
                Save();
                RefreshWorld();
            });
            note("Start over at the end. Off: stop on the last keyframe.");
            BSML::Lite::CreateToggle(rows, "Sync to song", work.script.syncToSong, [](bool on) {
                work.script.syncToSong = on;
                Save();
            });
            note("Follow the song's time, pausing with it. Off: its own clock.");
            work.modal->Show();
            Settings::MoveCanvasesToUI(work.center.ptr());
        }

        // ---- Screens ----

        // Center, without a script open: the scripts and what to do with the selected one.
        void BuildList(RectTransform* root) {
            bool const has = !work.selected.empty();
            bool const readable = !work.script.frames.empty();
            struct Action {
                char const* label;
                char const* hint;
                bool enabled;
                void (*run)();
            };
            Action const actions[]{
                {"Create", "Make a new script and open it.", true, [] { CreateScript(); }},
                {"Edit", "Open the selected script's keyframes.", has && readable, [] { OpenEditor(); }},
                {"Clone", "Copy the selected script under a new name.", has, [] { CloneScript(); }},
                {"Rename", "Rename the selected script. Cameras using it follow.", has, [] { RenameScript(); }},
                {"Delete", "Delete the selected script. Cameras using it stop using it.", has, [] { DeleteScript(); }}};
            float y = .92f;
            for (auto const& action : actions) {
                auto button = Button(root, action.label, 0, y - .12f, .26f, y, action.run);
                button->set_interactable(action.enabled);
                Hint(button, action.hint);
                y -= .15f;
            }
            std::vector<std::string> names, items;
            for (auto const& [name, script] : work.scripts) {
                names.push_back(name);
                items.push_back(name + "  ·  " + ScriptSummary(script));
            }
            int const selected = int(std::ranges::find(names, work.selected) - names.begin());
            List(Panel(root, .29f, .1f, 1, .96f), items, selected, [names](int index) {
                if (index >= 0 && size_t(index) < names.size()) SelectScript(names[index]);
            });
            if (names.empty()) Label(root, "No scripts yet. Create one to start.", 3.4f, .29f, .45f, 1, .6f);
            if (work.status.empty())
                Report(std::format("{} scripts · select one to preview, assign, clone, rename or delete.", names.size()));
        }

        // Center, with a script open: its settings, keyframes and the keyframe actions.
        void BuildEditor(RectTransform* root) {
            auto& s = work.script;
            std::vector<std::string> items;
            for (int i = 0; i < int(s.frames.size()); ++i) items.push_back(FrameSummary(s, i));
            List(Panel(root, 0, .1f, .68f, .96f), items, work.frame, [](int index) { SelectFrame(index); });
            int const last = int(s.frames.size()) - 1;
            // The same column of buttons as the script list's, led by Add.
            auto add = BSML::Lite::CreateUIButton(root, "Add Keyframe", "PlayButton", [] { AddFrame(); });
            if (auto fitter = add->GetComponent<UI::ContentSizeFitter*>()) fitter->set_enabled(false);
            Place(add->get_transform().cast<RectTransform>(), .71f, .8f, 1, .93f);
            Hint(add, "Add a keyframe after the selected one, then grab its camera to place it.");
            auto up = Button(root, "Move Up", .71f, .65f, 1, .77f, [] { MoveFrame(-1); });
            up->set_interactable(work.frame > 0);
            Hint(up, "Move the selected keyframe earlier.");
            auto down = Button(root, "Move Down", .71f, .5f, 1, .62f, [] { MoveFrame(1); });
            down->set_interactable(work.frame < last);
            Hint(down, "Move the selected keyframe later.");
            auto remove = Button(root, "Delete", .71f, .35f, 1, .47f, [] { RemoveFrame(); });
            remove->set_interactable(s.frames.size() > kMinFrames);
            Hint(remove, "Delete the selected keyframe.");
            Hint(Button(root, "More Settings", .71f, .2f, 1, .32f, [] { MoreSettings(); }), "Loop and Sync to song for this script.");
        }

        void BuildCenter() {
            work.rebuildCenter = false;
            RemoveModals();
            RemovePanel(work.centerPanel);
            auto root = Panel(work.center->get_transform(), .02f, .02f, .98f, .98f);
            work.centerPanel = root->get_gameObject();
            work.statusText = Label(root, work.status, 3, 0, 0, 1, .07f);
            if (work.editing) BuildEditor(root);
            else BuildList(root);
        }

        // Right, without a script open: which cameras use the selected script.
        void BuildAssign(RectTransform* root) {
            Label(root, work.selected.empty() ? "No script selected" : "Use \"" + work.selected + "\" on", 3.6f, 0, .9f, 1, 1);
            auto rows = SettingsRows(Panel(root, 0, 0, 1, .88f));
            if (work.selected.empty()) return;
            bool any = false;
            for (auto const& camera : work.cameras) {
                if (camera.type == CameraType::FirstPerson) continue;
                any = true;
                bool const on = std::ranges::find(camera.movement.scripts, work.selected) != camera.movement.scripts.end();
                Hint(BSML::Lite::CreateToggle(rows, camera.name, on, [name = camera.name](bool value) { Assign(name, value); }),
                     "Use this script on this camera. With several scripts, the camera picks one at random each song.");
            }
            RowText(rows, any ? "Keyframes are world positions on cameras with From origin on (Cameras > Placement)." : "No positionable cameras. Add one on the Cameras page.");
        }

        // Right, with a script open: the selected keyframe.
        void BuildFrame(RectTransform* root) {
            if (work.script.frames.empty()) return;
            auto const& f = work.script.frames[work.frame];
            Label(root, std::format("Keyframe {}", work.frame + 1), 4, 0, .9f, 1, 1)->set_color(kHighlight);
            auto rows = SettingsRows(Panel(root, 0, 0, 1, .88f));
            using Field = float MovementFrame::*;
            auto number = [&](char const* label, char const* hint, float value, float step, float min, float max, auto apply) {
                auto setting = BSML::Lite::CreateIncrementSetting(rows, label, step < 1 ? 2 : 0, step, std::clamp(value, min, max), min, max,
                                                                  [apply](float v) { apply(work.script.frames[work.frame], v); });
                Hint(setting, hint);
                return setting;
            };
            auto timing = [](Field field) {
                return [field](MovementFrame& frame, float v) {
                    frame.*field = v;
                    TimingChanged();
                };
            };
            number("Duration (s)", "Seconds to move here from the previous keyframe.", f.duration, .1f, 0, 120, timing(&MovementFrame::duration));
            number("Hold (s)", "Seconds to stay here before moving on.", f.holdTime, .1f, 0, 120, timing(&MovementFrame::holdTime));
            auto fov = number("FOV", "Field of view at this keyframe. Camera's: keep the camera's own.", f.fov, 1, 0, 179, timing(&MovementFrame::fov));
            fov->formatter = [](float v) -> StringW { return v <= 0 ? "Camera's" : std::format("{:.0f}", v); };
            fov->UpdateState();
            Choice(rows->get_transform(), "Transition", "Linear moves at a steady speed. Eased starts and ends slowly.", {"Linear", "Eased"},
                   f.eased ? 1 : 0, [](size_t i) {
                work.script.frames[work.frame].eased = i == 1;
                TimingChanged();
            });
            char const* axes[]{"X", "Y", "Z"};
            for (int i = 0; i < 3; ++i)
                number(std::format("Position {} (m)", axes[i]).c_str(), "Fine-tune where this keyframe's camera is. Grabbing the camera also moves it.",
                       f.position[i], .05f, -100, 100, [i](MovementFrame& frame, float v) {
                    frame.position[i] = v;
                    Save();
                    RefreshWorld();
                });
            for (int i = 0; i < 3; ++i)
                number(std::format("Rotation {}", axes[i]).c_str(), "Fine-tune where this keyframe's camera points, in degrees.",
                       f.rotation[i], 1, -360, 360, [i](MovementFrame& frame, float v) {
                    frame.rotation[i] = v;
                    Save();
                    RefreshWorld();
                });
        }

        void BuildRight() {
            work.rebuildRight = false;
            RemovePanel(work.rightPanel);
            auto root = Panel(work.right->get_transform(), .04f, .04f, .96f, .96f);
            work.rightPanel = root->get_gameObject();
            if (work.editing) BuildFrame(root);
            else BuildAssign(root);
        }

        void Scrub(float value) {
            work.time = value;
            work.playing = false;
            SetPlayLabel();
        }

        // A filled image between two fractions of bar's width (and of its height). The game's curved
        // image: a plain one draws flat, away from the curved screen where the pointer hits it.
        UI::Image* Bar(RectTransform* bar, float x0, float x1, float y0, float y1, float width, Color color, bool raycast = false) {
            auto image = BSML::Lite::CreateImage(bar, BSML::Utilities::ImageResources::GetWhitePixel());
            auto rect = image->get_rectTransform();
            Place(rect.ptr(), x0, y0, x1, y1);
            rect->set_offsetMin(Vector2(-width / 2, 0));
            rect->set_offsetMax(Vector2(width / 2, 0));
            image->set_color(color);
            image->set_raycastTarget(raycast);
            return image;
        }

        StudioTimeline* Timeline(Transform* parent, MovementScript const& s) {
            auto bar = Panel(parent, 0, 0, 1, 1);
            bar->get_gameObject()->AddComponent<UI::LayoutElement*>()->set_preferredHeight(6);
            auto hit = Bar(bar, 0, 1, 0, 1, 0, Color(0, 0, 0, 0), true);
            hit->get_rectTransform()->set_offsetMin(Vector2(-8, -3));
            hit->get_rectTransform()->set_offsetMax(Vector2(8, 3));
            Bar(bar, 0, 1, .4f, .6f, 0, Color(1, 1, 1, .15f));
            auto fraction = [&](float t) { return s.duration > 0 ? std::clamp(t / s.duration, 0.0f, 1.0f) : 0.0f; };
            for (auto const& f : s.frames)
                if (f.holdTime > 0) Bar(bar, fraction(f.transitionEndTime), fraction(f.endTime), .25f, .75f, 0, Color(0, .75f, 1, .3f));
            auto fill = Bar(bar, 0, 0, .4f, .6f, 0, Color(0, .75f, 1, .6f));
            for (int i = 0; i < int(s.frames.size()); ++i) {
                float const x = fraction(s.frames[i].transitionEndTime);
                Bar(bar, x, x, .15f, .85f, .5f, work.editing && i == work.frame ? kHighlight : Color(1, 1, 1, .7f));
            }
            auto handle = Bar(bar, 0, 0, 0, 1, 1.2f, Color(1, 1, 1, 1));
            auto timeline = hit->get_gameObject()->AddComponent<StudioTimeline*>();
            timeline->track = bar;
            timeline->fill = fill->get_rectTransform().ptr();
            timeline->handle = handle->get_rectTransform().ptr();
            timeline->length = s.duration;
            timeline->SetTime(work.time);
            return timeline;
        }

        // Left: the preview (kept while the studio is open), the timeline and Play.
        void BuildLeft() {
            work.rebuildLeft = false;
            auto view = work.left->get_transform();
            if (!work.previewOpen) {
                auto area = Panel(view, 0, .32f, 1, 1);
                work.previewPanel = area->get_gameObject();
                OpenStudioPreview(area);
                work.previewOpen = true;
            }
            RemovePanel(work.leftPanel);
            auto root = Panel(view, .04f, 0, .96f, .3f);
            work.leftPanel = root->get_gameObject();
            work.timeline.clear();
            work.timeText.clear();
            work.playLabel.clear();
            auto const& s = work.script;
            if (s.frames.empty()) {
                Label(root, work.selected.empty() ? "Create a script to preview it here." : "This script can't be read.", 3.2f, 0, .4f, 1, .9f);
                return;
            }
            auto rows = BSML::Lite::CreateVerticalLayoutGroup(root);
            Place(rows->get_transform().cast<RectTransform>(), 0, 0, 1, 1);
            if (auto fitter = rows->GetComponent<UI::ContentSizeFitter*>()) fitter->set_enabled(false);
            rows->set_childControlHeight(true);
            rows->set_childForceExpandHeight(false);
            rows->set_childControlWidth(true);
            rows->set_childForceExpandWidth(true);
            rows->set_spacing(1);
            auto timeline = Timeline(rows->get_transform(), s);
            Hint(timeline, "Drag to scrub through the script. Ticks are keyframes; shaded parts are holds.");
            work.timeline = timeline;
            // Play and the time, centered at their own widths, in a lower row than the settings use.
            auto transport = Row(rows->get_transform());
            transport->GetComponent<UI::LayoutElement*>()->set_preferredHeight(6);
            auto group = transport->GetComponent<UI::HorizontalLayoutGroup*>();
            group->set_childForceExpandWidth(false);
            group->set_childForceExpandHeight(false);
            group->set_childAlignment(TextAnchor::MiddleCenter);
            // The same button as Create and Edit, at its own width.
            auto play = BSML::Lite::CreateUIButton(transport, work.playing ? "Pause" : "Play", [] {
                auto const& script = work.script;
                if (!work.playing && work.time >= script.duration - .01f) work.time = 0;
                work.playing = !work.playing;
                SetPlayLabel();
            });
            if (auto fitter = play->GetComponent<UI::ContentSizeFitter*>()) fitter->set_enabled(false);
            // BSML's button keeps a minimum height taller than this row, which made it oversized.
            if (auto element = play->GetComponent<UI::LayoutElement*>()) {
                element->set_minHeight(0);
                element->set_preferredHeight(6);
            }
            Hint(play, "Play the script from the playhead.");
            work.playLabel = play->GetComponentInChildren<TMPro::TextMeshProUGUI*>();
            auto timeText = BSML::Lite::CreateText(transport, "", TMPro::FontStyles::Normal, 3.2f);
            timeText->set_alignment(TMPro::TextAlignmentOptions::Center);
            timeText->get_gameObject()->AddComponent<UI::LayoutElement*>()->set_preferredWidth(28);
            work.timeText = timeText;
        }

        // Every frame while the studio is open.
        void Tick() {
            bool const rebuilt = work.rebuildCenter || work.rebuildLeft || work.rebuildRight;
            if (work.rebuildCenter) BuildCenter();
            if (work.rebuildRight) BuildRight();
            if (work.rebuildLeft) BuildLeft();
            if (rebuilt)
                for (auto* screen : {&work.center, &work.left, &work.right})
                    if (*screen) Settings::MoveCanvasesToUI(screen->ptr());
            ShowKeyboardWhenReady();
            auto& s = work.script;
            if (s.frames.empty()) return;
            if (work.timeline) work.timeline->UpdateScrub();

            // One marker moves at a time; while it does, the preview looks through it.
            std::optional<Pose> dragged;
            for (int i = 0; i < int(work.markers.size()); ++i) {
                auto const change = work.markers[i]->Update();
                if (change == WorldCamGizmo::Change::Idle) continue;
                auto const pose = work.markers[i]->Pose();
                if (change == WorldCamGizmo::Change::Moving) {
                    work.dragging = i;
                    work.playing = false;
                    dragged = pose;
                    continue;
                }
                work.dragging = -1;
                SetFramePose(s.frames[i], pose);
                if (Save()) Report(std::format("Keyframe {} moved.", i + 1));
                SelectFrame(i);
                RefreshWorld();
            }

            if (work.playing) {
                work.time += Time::get_unscaledDeltaTime();
                if (work.time > s.duration) {
                    if (s.loop && s.duration > 0) {
                        work.time = std::fmod(work.time, s.duration);
                    } else {
                        work.time = s.duration;
                        work.playing = false;
                        SetPlayLabel();
                    }
                }
                if (work.timeline) work.timeline->SetTime(work.time);
            }
            if (work.timeText) work.timeText->set_text(std::format("{:.1f} / {:.1f} s", work.time, s.duration));

            auto const [pose, fov] = dragged ? std::pair{*dragged, FrameFov(s, work.dragging)} : PoseAt(s, work.time);
            SetStudioPreviewPose(pose, fov);
            if (work.dot) work.dot->get_transform()->set_position(pose.position);
            if (auto head = Camera::get_main()) {
                auto const eye = head->get_transform()->get_position();
                for (auto& label : work.labels) {
                    if (!label->root) continue;
                    auto const at = label->root->get_position();
                    Vector3 const away(at.x - eye.x, at.y - eye.y, at.z - eye.z);
                    if (away.x * away.x + away.y * away.y + away.z * away.z > .0001f) label->root->set_rotation(Quaternion::LookRotation(away));
                }
            }
        }

        void StartSession() {
            work.editing = false;
            work.previewOpen = false;
            work.status.clear();
            LoadFiles();
            SelectScript(work.selected);
        }

        void EndSession() {
            // Our custom scene pop skips MetaCore's normal cleanup and its subscribers' end-of-map cleanup.
            constexpr int kMetaCoreMapEnded = 17;  // MetaCore::Events::MapEnded (public event ID)
            for (auto const& mod : modloader::get_loaded()) {
                if (!mod.handle) continue;
                auto finish = reinterpret_cast<void (*)(bool, bool)>(dlsym(mod.handle, "_ZN8MetaCore9Internals6FinishEbb"));
                auto broadcast = reinterpret_cast<bool (*)(int)>(dlsym(mod.handle, "_ZN8MetaCore6Events9BroadcastEi"));
                if (!finish || !broadcast) continue;
                finish(true, false);
                if (!broadcast(kMetaCoreMapEnded)) WARNING("Studio: MetaCore rejected the end-of-map notification");
                INFO("Studio: cleared MetaCore gameplay state and notified end-of-map listeners before unloading");
                break;
            }
            CloseStudioPreview();
            ClearWorld();
            RemoveModals();
            RemovePanel(work.previewPanel);
            work.previewOpen = false;
            work.editing = false;
            work.playing = false;
        }

        // ---- Entering and leaving the environment ----

        bool Holds(Transform* parent) {
            for (int i = 0, n = parent->get_childCount(); i < n; ++i) {
                auto child = parent->GetChild(i);
                if (kKeep.contains(static_cast<std::string>(child->get_name())) || Holds(child)) return true;
            }
            return false;
        }

        // Turns off everything under parent except the kept objects and the parents that hold them.
        void KeepOnly(Transform* parent) {
            for (int i = 0, n = parent->get_childCount(); i < n; ++i) {
                auto child = parent->GetChild(i);
                if (kKeep.contains(static_cast<std::string>(child->get_name()))) continue;
                if (Holds(child)) KeepOnly(child);
                else child->get_gameObject()->SetActive(false);
            }
        }

        // The song never starts, so nothing switches the environment's lights on: send them the
        // environment's default lightshow.
        void LightEnvironment() {
            auto updater = Object::FindObjectOfType<BeatmapCallbacksUpdater*>(true);
            if (!updater || !updater->_beatmapCallbacksController) {
                WARNING("Studio: no beatmap callbacks, so the lights stay off");
                return;
            }
            auto lights = BeatmapData::New_ctor(4);
            lights->updateAllBeatmapDataOnInsert = true;
            DefaultEnvironmentEventsFactory::InsertDefaultEvents(lights);
            for (auto node = lights->allBeatmapDataItems->get_First(); node; node = node->get_Next())
                if (auto event = il2cpp_utils::try_cast<BeatmapEventData>(node->get_Value()))
                    updater->_beatmapCallbacksController->TriggerBeatmapEvent(*event);
        }

        void Leave();

        void Closed() {
            Guard("Restoring the menu after the studio", [] {
                // The studio opens from BeatCam's settings, which only the main menu (Default) shows.
                if (menuEnvironment) menuEnvironment->ShowEnvironmentType(MenuEnvironmentManager::MenuEnvironmentType::Default);
                if (menuFloor) menuFloor->SetActive(true);
                // Leaving the level's scenes leaves the view faded out, as after a song (Qounters++ fades in here too).
                if (auto fade = Object::FindObjectOfType<FadeInOutController*>()) fade->FadeIn();
                if (auto music = Object::FindObjectOfType<SongPreviewPlayer*>()) music->CrossfadeToDefault();
            });
            state = State::Closed;
            INFO("Studio closed");
            if (auto exit = std::exchange(onExit, nullptr)) Guard("Returning to the BeatCam settings", exit);
        }

        void Opened() {
            if (state != State::Opening) return;
            bool const ok = Guard("Opening the studio", [] {
                if (auto gameplay = GameObject::Find("StandardGameplay")) KeepOnly(gameplay->get_transform());
                else WARNING("Studio: StandardGameplay not found; the level may play");
                // The score HUD sits in the environment, outside StandardGameplay.
                for (auto hud : Object::FindObjectsOfType<CoreGameHUDController*>()) hud->get_gameObject()->SetActive(false);
                // The game turns garbage collection off for songs; the studio has no song to protect.
                if (auto gc = GameObject::Find("DisableGCWhileEnabled")) gc->SetActive(false);
                // The menu's rig, pointers and screens come back; its floor and lights stay off.
                if (menuEnvironment) menuEnvironment->get_transform()->get_root()->get_gameObject()->SetActive(true);
                if (auto floor = GameObject::Find("MenuEnvironmentCore")) {
                    floor->SetActive(false);
                    menuFloor = floor;
                }
                // Only one EventSystem handles input, and it must be the menu's.
                auto* const menuInput = menuEvents ? menuEvents.ptr() : nullptr;
                for (auto events : Object::FindObjectsOfType<EventSystems::EventSystem*>())
                    if (events != menuInput) {
                        INFO("Studio: turning off the level's EventSystem on {}", static_cast<std::string>(events->get_name()));
                        events->set_enabled(false);
                    }
                LightEnvironment();
                // The menu cameras, now in the environment; the studio's preview joins their rig.
                RestoreMenuOutput();
                parent->PresentFlowCoordinator(flow.ptr(), nullptr, HMUI::ViewController::AnimationDirection::Horizontal, true, false);
            });
            state = State::Open;
            INFO("Studio open");
            if (!ok) Leave();  // never strand the player in a half-built level
        }

        void Leave() {
            if (state != State::Open) return;
            state = State::Closing;
            Guard("Closing the studio's world objects", [] { EndSession(); });
            bool const ok = Guard("Leaving the studio", [] {
                std::function<void()> dismiss = [] {
                    Guard("Closing the studio screens", [] {
                        if (flow && parent && parent->_childFlowCoordinator == flow.ptr())
                            parent->DismissFlowCoordinator(flow.ptr(), HMUI::ViewController::AnimationDirection::Horizontal, nullptr, true);
                    });
                };
                std::function<void(Zenject::DiContainer*)> closed = [](Zenject::DiContainer*) { Closed(); };
                starter->_gameScenesManager->PopScenes(.25f, custom_types::MakeDelegate<System::Action*>(dismiss),
                                                       custom_types::MakeDelegate<System::Action_1<Zenject::DiContainer*>*>(closed));
            });
            if (!ok) state = State::Open;  // the back button can try again
        }

        void Back() {
            if (work.editing) CloseEditor();
            else Leave();
        }
    }

    bool Active() { return state != State::Closed; }

    bool Enter(HMUI::FlowCoordinator* owner, std::function<void()> exit) {
        if (state != State::Closed || !owner) return false;
        return Guard("Entering the studio", [&] {
            // The game's own test-level starter: its level only carries the scene load.
            auto starters = Resources::FindObjectsOfTypeAll<SimpleLevelStarter*>();
            if (starters.size() == 0) throw std::runtime_error("no SimpleLevelStarter");
            starter = starters[starters.size() - 1];
            auto helper = starter->_menuTransitionsHelper;
            auto asset = starter->_beatmapLevel;
            UnityW<BeatmapLevelSO> levelAsset = asset->IsValid() ? asset->get_Asset().try_cast<BeatmapLevelSO>().value_or(nullptr)
                                                                 : asset->LoadAssetAsync().WaitForCompletion();
            if (!levelAsset) throw std::runtime_error("the test level did not load");
            auto level = BeatmapLevelExtensions::ToRuntime(levelAsset);
            BeatmapKey key(starter->_beatmapCharacteristic, starter->_beatmapDifficulty, level->levelID);

            auto overrides = OverrideEnvironmentSettings::New_ctor();
            if (auto environment = starter->_environmentsListModel->GetEnvironmentInfoBySerializedName("DefaultEnvironment")) {
                overrides->overrideEnvironments = true;
                overrides->SetEnvironmentInfoForType(environment->environmentType, environment);
            } else {
                WARNING("Studio: the Default Environment was not found; using the test level's own");
            }
            if (!setupData) {
                setupData = Object::Instantiate(helper->_standardLevelScenesTransitionSetupData.ptr());
                setupData->set_hideFlags(HideFlags::DontUnloadUnusedAsset);
            }
            setupData->Init("BeatCam Studio", byref(key), level, overrides, nullptr, false, nullptr, starter->_gameplayModifiers,
                            starter->_playerDataModel->playerData->playerSpecificSettings, nullptr, starter->_environmentsListModel,
                            helper->_audioClipAsyncLoader, helper->_beatmapDataLoader, helper->_settingsManager, "",
                            helper->_beatmapLevelsModel, helper->_beatmapLevelsEntitlementModel, false, false,
                            System::Nullable_1<RecordingToolManager_SetupData>(false, {}));

            // Made here, in the menu's scene, so they outlive the level's.
            if (!flow) {
                flow = BSML::Helpers::CreateFlowCoordinator<StudioFlow*>();
                flow->view = BSML::Helpers::CreateViewController<StudioView*>();
                flow->left = BSML::Helpers::CreateViewController();
                flow->right = BSML::Helpers::CreateViewController();
            }
            work.center = flow->view;
            work.left = flow->left;
            work.right = flow->right;
            StartSession();
            parent = owner;
            onExit = std::move(exit);
            menuEvents = EventSystems::EventSystem::get_current();
            menuEnvironment = Object::FindObjectOfType<MenuEnvironmentManager*>();

            std::function<void(Zenject::DiContainer*)> opened = [](Zenject::DiContainer*) { Opened(); };
            starter->_gameScenesManager->PushScenes(setupData.ptr(), .25f, nullptr,
                                                    custom_types::MakeDelegate<System::Action_1<Zenject::DiContainer*>*>(opened));
            state = State::Opening;
            if (menuEnvironment) menuEnvironment->ShowEnvironmentType(MenuEnvironmentManager::MenuEnvironmentType::None);
            INFO("Studio opening");
        });
    }
}

namespace BeatCam {
    void StudioTimeline::SetTime(float time) {
        float const fraction = length > 0 ? std::clamp(time / length, 0.0f, 1.0f) : 0.0f;
        fill->set_anchorMax(Vector2(fraction, .6f));
        handle->set_anchorMin(Vector2(fraction, 0));
        handle->set_anchorMax(Vector2(fraction, 1));
    }

    void StudioTimeline::OnPointerDown(EventSystems::PointerEventData* eventData) {
        if (capturedEvent || eventData->get_button() != EventSystems::PointerEventData::InputButton::Left) return;
        auto events = EventSystems::EventSystem::get_current();
        if (events) {
            auto input = events->get_currentInputModule().try_cast<VRUIControls::VRInputModule>().value_or(nullptr);
            if (input) {
                auto pointer = input->get_vrPointer();
                if (pointer) controller = pointer->get_lastSelectedVrController().ptr();
            }
        }
        capturedEvent = eventData;
        projectionOffset = 0;
        UpdateScrub();
    }

    void StudioTimeline::OnPointerUp(EventSystems::PointerEventData* eventData) {
        if (eventData != capturedEvent) return;
        UpdateScrub();
        OnDisable();
    }

    void StudioTimeline::OnDisable() {
        capturedEvent = nullptr;
        controller = nullptr;
    }

    void StudioTimeline::OnApplicationFocus(bool focused) {
        if (!focused) OnDisable();
    }

    void StudioTimeline::UpdateScrub() {
        if (!capturedEvent) return;
        auto bounds = track->get_rect();
        float const width = bounds.get_width();
        if (width <= 0) return;

        Vector2 hit;
        bool const onTrack = capturedEvent->get_pointerCurrentRaycast().get_gameObject() == get_gameObject() &&
            RectTransformUtility::ScreenPointToLocalPointInRectangle(track, capturedEvent->get_position(),
                                                                     capturedEvent->get_pressEventCamera(), byref(hit));
        float x;
        if (controller) {
            if (!controller->get_isActiveAndEnabled() || !controller->get_poseValid()) {
                OnDisable();
                return;
            }
            auto aim = controller->get_viewAnchorTransform();
            if (!aim) aim = controller->get_transform();
            auto const origin = track->InverseTransformPoint(aim->get_position());
            auto const direction = track->InverseTransformVector(aim->get_forward());
            if (std::abs(direction.z) < .001f) return;
            float const distance = -origin.z / direction.z;
            if (distance < 0) return;
            float const projectedX = origin.x + direction.x * distance;
            // Use the game's curved UI hit while available. Keep tracking the same laser on the
            // track plane after it leaves the hitbox, with an offset to keep that transition continuous.
            if (onTrack) projectionOffset = hit.x - projectedX;
            x = projectedX + projectionOffset;
        } else {
            if (!onTrack) return;
            x = hit.x;
        }

        float const fraction = std::clamp((x - bounds.get_xMin()) / width, 0.0f, 1.0f);
        float const time = fraction * length;
        Studio::Scrub(time);
        SetTime(time);
    }

    void StudioView::LateUpdate() {
        if (Studio::state != Studio::State::Open) return;
        Studio::Guard("Updating the studio", [] { Studio::Tick(); });
    }

    void StudioFlow::DidActivate(bool firstActivation, bool, bool) {
        if (firstActivation) {
            set_showBackButton(true);
            ProvideInitialViewControllers(view, left, right, nullptr, nullptr);
        }
        Studio::ShowTitle();
    }

    void StudioFlow::BackButtonWasPressed(HMUI::ViewController*) { Studio::Back(); }
}
