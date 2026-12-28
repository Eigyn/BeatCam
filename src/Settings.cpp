#include "Settings.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <format>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AreaHistory.hpp"
#include "AvatarMenu.hpp"
#include "CameraStore.hpp"
#include "Config.hpp"
#include "CullingMask.hpp"
#include "GlobalNamespace/MainSettingsMenuViewController.hpp"
#include "HMUI/FlowCoordinator.hpp"
#include "HMUI/TextSegmentedControl.hpp"
#include "HMUI/ViewController.hpp"
#include "Icons.hpp"
#include "Microphone.hpp"
#include "PreviewEditor.hpp"
#include "Recording.hpp"
#include "SpectatorCamera.hpp"
#include "Studio.hpp"
#include "System/Action_2.hpp"
#include "UiKit.hpp"
#include "UnityEngine/Canvas.hpp"
#include "UnityEngine/Events/UnityAction.hpp"
#include "UnityEngine/RectTransform.hpp"
#include "UnityEngine/Resources.hpp"
#include "UnityEngine/SceneManagement/Scene.hpp"
#include "UnityEngine/Time.hpp"
#include "UnityEngine/UI/LayoutElement.hpp"
#include "UnityEngine/UI/Toggle.hpp"
#include "XrCapture.hpp"
#include "bsml/shared/BSML-Lite.hpp"
#include "bsml/shared/BSML.hpp"
#include "bsml/shared/BSML/Components/Keyboard/ModalKeyboard.hpp"
#include "bsml/shared/BSML/Components/Settings/IncrementSetting.hpp"
#include "bsml/shared/BSML/Components/Settings/SliderSetting.hpp"
#include "bsml/shared/BSML/Components/Settings/ToggleSetting.hpp"
#include "bsml/shared/BSML/Components/TabSelector.hpp"
#include "bsml/shared/Helpers/creation.hpp"
#include "bsml/shared/Helpers/utilities.hpp"
#include "custom-types/shared/delegate.hpp"
#include "logging.hpp"

namespace BeatCam::Settings {
    struct Menu;
}

DECLARE_CLASS_CODEGEN(BeatCam, SettingsView, HMUI::ViewController) {
    DECLARE_OVERRIDE_METHOD_MATCH(void, OnDestroy, &HMUI::ViewController::OnDestroy);
    DECLARE_INSTANCE_METHOD(void, LateUpdate);

   public:
    BeatCam::Settings::Menu* menu = nullptr;
};

DECLARE_CLASS_CODEGEN(BeatCam, SettingsFlow, HMUI::FlowCoordinator) {
    DECLARE_OVERRIDE_METHOD_MATCH(void, DidActivate, &HMUI::FlowCoordinator::DidActivate,
                                  bool firstActivation, bool addedToHierarchy, bool screenSystemEnabling);
    DECLARE_OVERRIDE_METHOD_MATCH(void, DidDeactivate, &HMUI::FlowCoordinator::DidDeactivate,
                                  bool removedFromHierarchy, bool screenSystemDisabling);
    DECLARE_OVERRIDE_METHOD_MATCH(void, BackButtonWasPressed, &HMUI::FlowCoordinator::BackButtonWasPressed,
                                  HMUI::ViewController* topViewController);
    DECLARE_INSTANCE_FIELD(BeatCam::SettingsView*, view);
};

DEFINE_TYPE(BeatCam, SettingsView);
DEFINE_TYPE(BeatCam, SettingsFlow);

using namespace UnityEngine;

namespace BeatCam::Settings {
    using namespace Ui;
    using CanvasLayout::PreviewMode;

    namespace {
        enum class Page { Cameras, Scenes, Canvas, Recording, Scripts };
        enum class CameraTab { General, Placement, Visibility, Smoothing, Display };
        enum class SceneTab { Scenes, Custom };
        enum class RecordingTab { Video, Audio, Preview };

        constexpr std::string_view kPageTabs = R"BSML(
            <tab-selector tab-tag='beatcam-page'/>
            <tab tags='beatcam-page' tab-name='Cameras'/>
            <tab tags='beatcam-page' tab-name='Scenes'/>
            <tab tags='beatcam-page' tab-name='Canvas'/>
            <tab tags='beatcam-page' tab-name='Recording'/>
            <tab tags='beatcam-page' tab-name='Movement Scripts'/>
        )BSML";

        std::vector<std::string_view> SubTabs(Page page, bool displayRevealed) {
            switch (page) {
                case Page::Cameras:
                    if (displayRevealed) return {"General", "Placement", "Visibility", "Smoothing", "Display"};
                    return {"General", "Placement", "Visibility", "Smoothing"};
                case Page::Scenes: return {"Scenes", "Custom scenes"};
                case Page::Recording: return {"Video", "Audio", "Preview"};
                case Page::Canvas:
                case Page::Scripts: break;
            }
            return {};
        }

        // Camera2's Replay, multiplayer and modmap scenes are not detected yet.
        struct SceneOption {
            char const* label;
            SceneType type;
            char const* hint;
        };
        constexpr SceneOption kScenes[]{
            {"Menu", SceneType::Menu, "Use this camera in the menus. Songs also use Menu when no other scene has cameras."},
            {"Playing", SceneType::Playing, "Use this camera during songs."},
            {"Playing 360°", SceneType::Playing360, "Use this camera during 360° and 90° songs."}};

        struct StyleOption {
            char const* label;
            CameraStyle style;
            float left, bottom;
        };
        constexpr StyleOption kStyles[]{
            {"Default", CameraStyle::Default, .10f, .65f}, {"Side", CameraStyle::Side, .52f, .65f},
            {"Back", CameraStyle::Back, .10f, .50f}, {"Third Person", CameraStyle::ThirdPerson, .52f, .50f},
            {"Avatar", CameraStyle::Avatar, .31f, .35f}};

        char const* CameraNameError(CameraNameStatus status) {
            switch (status) {
                case CameraNameStatus::Available: return "";
                case CameraNameStatus::Invalid: return "Use a shorter name without filename symbols or a trailing period.";
                case CameraNameStatus::InUse: return "A camera with that name already exists.";
                case CameraNameStatus::Unavailable: return "The camera folder could not be accessed.";
            }
            return "";
        }

        using SmoothFollow = decltype(CameraConfig::smoothFollow);
        struct Axis {
            char const* label;
            Range SmoothFollow::* range;
            float reach;  // the slider runs from -reach to reach; either end means no limit
            float step;
        };
        constexpr Axis kAxes[]{
            {"Position X", &SmoothFollow::posX, 10, .1f}, {"Position Y", &SmoothFollow::posY, 10, .1f},
            {"Position Z", &SmoothFollow::posZ, 10, .1f}, {"Rotation X", &SmoothFollow::rotX, 180, 5},
            {"Rotation Y", &SmoothFollow::rotY, 180, 5},  {"Rotation Z", &SmoothFollow::rotZ, 180, 5}};

        Vector2 StockSettingsTabSize() {
            Vector2 size(0, 0);
            for (auto view : Resources::FindObjectsOfTypeAll<GlobalNamespace::MainSettingsMenuViewController*>()) {
                if (!view || !view->_settingsMenuSegmentedControl) continue;
                auto segmented = view->_settingsMenuSegmentedControl->get_transform().cast<RectTransform>();
                auto rect = segmented->get_rect();
                if (rect.get_width() < 30 || rect.get_height() < 3) continue;
                size = Vector2(rect.get_width(), rect.get_height());
                // Prefer the instantiated Quest settings screen over other platforms' prefabs.
                if (view->get_gameObject()->get_scene().IsValid()) return size;
            }
            return size.x > 0 ? size : Vector2(100, 8);
        }

        void SizeTopTabs(BSML::TabSelector* tabs, Vector2 size) {
            auto control = tabs->textSegmentedControl;
            auto rect = control->get_transform().cast<RectTransform>();
            rect->set_anchorMin(Vector2(.5f, 1));
            rect->set_anchorMax(Vector2(.5f, 1));
            rect->set_pivot(Vector2(.5f, 1));
            rect->set_anchoredPosition(Vector2(0, -1));
            rect->set_sizeDelta(size);
            FitCells(control, size);
            INFO("Settings tabs use a {:.1f} × {:.1f} rect", size.x, size.y);
        }

        void SavePose(CameraConfig& camera, Pose pose) {
            auto const r = pose.rotation.get_eulerAngles();
            std::ranges::copy(std::array{pose.position.x, pose.position.y, pose.position.z}, camera.targetPos);
            std::ranges::copy(std::array{r.x, r.y, r.z}, camera.targetRot);
        }
    }

    // Three screens: the camera preview on the left, the pages in the center and the camera list on the right.
    struct Menu {
        Transform* center;
        SafePtrUnity<HMUI::ViewController> cameraListView;
        SafePtrUnity<HMUI::ViewController> previewView;
        SafePtrUnity<HMUI::FlowCoordinator> flow;
        SafePtrUnity<BSML::TabSelector> tabs;
        SafePtrUnity<GameObject> centerContent, cameraListPanel, previewPanel;
        SafePtrUnity<HMUI::CurvedTextMeshPro> statusText, layerText;
        bool displayRevealed = false;  // Move Display shows the Display sub tab from then on
        PreviewMode previewMode = PreviewMode::All;
        std::array<SafePtrUnity<BSML::SliderSetting>, 4> displayControls;  // x, y, width and height
        // Seconds until the menu output catches up with camera edits, or below 0 for none: several edits in a
        // row rebuild it once.
        float outputSync = -1;
        bool refreshingDisplay = false;  // RefreshDisplay is setting the sliders
        // A slider drag takes effect at once but is saved only when it settles: writing the file and redoing
        // textures and previews at every step would stutter. Either the selected camera's area or a volume.
        std::optional<CanvasLayout::Area> dragArea;
        int Config::* dragVolume = nullptr;
        int dragPercent = 0;
        float dragSettle = 0;  // seconds left
        struct Grab {
            CanvasLayout::Grip grip;
            CanvasLayout::Area from;
            Vector2 at;
            bool moved = false;
        };
        std::optional<Grab> grab;
        std::unique_ptr<PreviewEditor> editor;
        AreaHistory history;
        SafePtrUnity<BSML::CustomListTableData> cameraRows;
        SafePtrUnity<BSML::ModalView> modal;
        CameraSetup setup;
        Config config;
        Vector2 tabSize = Vector2(100, 8);
        Page page = Page::Cameras;
        std::array<int, 5> subTab{};
        std::string selected;
        bool active = false;
        bool rebuild = true;  // the center page
        bool rebuildList = true;
        bool rebuildPreview = true;
        bool previewOpen = false;
        bool moving = false;
        std::string status;

        CameraConfig const* CurrentCamera() const {
            auto it = std::ranges::find(setup.cameras, selected, &CameraConfig::name);
            return it == setup.cameras.end() ? nullptr : &*it;
        }

        void Report(std::string message) {
            if (message == status) return;
            status = std::move(message);
            if (statusText) statusText->set_text(status);
        }

        void Refresh() {
            config = LoadConfig();
            auto const before = std::exchange(setup, {LoadCameras(), LoadScenes()});  // only songs play the scripts
            // Camera files added or removed outside the menu: the list's rows would pick by old positions.
            if (!std::ranges::equal(before.cameras, setup.cameras, {}, &CameraConfig::name, &CameraConfig::name))
                rebuildList = rebuildPreview = true;
            history.Prune([this](std::string const& name) { return std::ranges::contains(setup.cameras, name, &CameraConfig::name); });
            if (!CurrentCamera()) {
                selected = setup.cameras.empty() ? "" : setup.cameras.front().name;
                if (setup.cameras.empty()) previewMode = PreviewMode::All;
                rebuildList = rebuildPreview = true;
            }
            rebuild = true;
        }

        void RefreshAll() {
            Refresh();
            rebuildList = rebuildPreview = true;
            SyncOutputNow();
        }

        void Select(std::string const& name) {
            if (selected == name) return;
            // Drop the handle now: releasing it later in this frame would save its pose to the new camera.
            StopMoving();
            selected = name;
            Report("");
            ShowLayer();
            if (previewMode != PreviewMode::All) rebuildPreview = true;
            else SelectPreviewCamera(name);
            ShowTitle();
            if (OnDisplayTab() && RefreshDisplay()) return;
            if (page == Page::Cameras || page == Page::Scenes) rebuild = true;
        }

        bool OnDisplayTab() const { return page == Page::Cameras && CameraTab(subTab[int(Page::Cameras)]) == CameraTab::Display; }

        CameraConfig Monitored(CameraConfig camera) const {
            camera.viewRect = CanvasLayout::PreviewArea(camera.viewRect, previewMode);
            return camera;
        }

        void ShowTitle() {
            auto camera = CurrentCamera();
            if (flow) flow->SetTitle(camera ? "BeatCam - " + camera->name : "BeatCam", HMUI::ViewController::AnimationType::None);
        }

        // X and Y end where the camera meets the far edge. False when the sliders aren't built.
        bool RefreshDisplay() {
            auto camera = CurrentCamera();
            if (!camera || !std::ranges::all_of(displayControls, [](auto const& c) { return bool(c); })) return false;
            auto const a = CanvasLayout::Fit(dragArea.value_or(camera->viewRect));
            float const values[]{a.x, a.y, a.width, a.height};
            refreshingDisplay = true;  // moving a slider's end can report a value; it isn't an edit
            for (int i = 0; i < 2; ++i) {
                auto& setting = *displayControls[i];
                float const room = 1 - values[i + 2];
                bool const movable = room >= .005f;
                setting.set_interactable(movable);
                if (movable) {
                    setting.slider->set_maxValue(room);
                    setting.slider->set_numberOfSteps(int(std::lround(room / .01f)) + 1);
                }
            }
            for (int i = 0; i < 4; ++i) displayControls[i]->set_Value(values[i]);
            refreshingDisplay = false;
            return true;
        }

        void SyncOutputNow() {
            outputSync = -1;
            SyncMenuOutput(config, setup);
        }

        void OpenPage(Page target, int sub) {
            if (!tabs) return;
            StopMoving();
            page = target;
            subTab[int(target)] = sub;
            tabs->textSegmentedControl->SelectCellWithNumber(int(target));
            tabs->TabSelected(tabs->textSegmentedControl, int(target));
            Report("");
            rebuild = true;
        }

        // Once a drag settles, and before anything else changes or reloads what it edits.
        void SaveDrag() {
            grab.reset();
            if (auto const volume = std::exchange(dragVolume, nullptr))
                ChangeOutput([volume, percent = dragPercent](Config& c) { c.*volume = percent; });
            if (!dragArea) return;
            auto const area = *std::exchange(dragArea, std::nullopt);
            auto const camera = CurrentCamera();
            if (!camera || area == CanvasLayout::Fit(camera->viewRect)) return;
            auto const before = camera->viewRect;
            if (SaveArea(area)) history.Add({selected, before, area});
        }

        bool SaveArea(CanvasLayout::Area area) {
            return ChangeCamera([area](CameraConfig& c) { c.viewRect = area; }, true);
        }

        void DragTo(CanvasLayout::Area area) {
            auto const camera = CurrentCamera();
            if (!camera) return;
            dragArea = area;
            auto shown = *camera;
            shown.viewRect = area;
            PreviewCameraArea(Monitored(std::move(shown)));
        }

        void SelectWithRow(std::string const& name) {
            if (name == selected) return;
            Select(name);
            auto const it = std::ranges::find(setup.cameras, name, &CameraConfig::name);
            if (rebuildList || !cameraRows || it == setup.cameras.end()) return;
            int const row = int(it - setup.cameras.begin());
            cameraRows->tableView->SelectCellWithIdx(row, false);
            cameraRows->tableView->ScrollToCellWithIdx(row, HMUI::TableView::ScrollPositionType::Center, false);
        }

        void StepHistory(bool redo) {
            SaveDrag();
            auto const next = redo ? history.ToRedo() : history.ToUndo();
            if (!next) return;
            auto const edit = *next;
            SelectWithRow(edit.camera);
            if (!SaveArea(redo ? edit.after : edit.before)) return;
            if (redo) history.Redone();
            else history.Undone();
            RefreshDisplay();
        }

        void ToggleCameraNames() {
            ChangeOutput([show = !config.cameraNames](Config& c) { c.cameraNames = show; });
            ShowPreviewNames(config.cameraNames);
        }

        void UpdateEditor() {
            auto const frame = previewOpen ? CameraPreviewFrame() : nullptr;
            if (!editor) {
                if (!frame) return;
                editor = std::make_unique<PreviewEditor>(PreviewEditor::Actions{
                    [this] { StepHistory(false); }, [this] { StepHistory(true); }, [this] { ToggleCameraNames(); }});
            }
            editor->Follow(frame);
            editor->ShowState(history.ToUndo(), history.ToRedo(), config.cameraNames);
            auto const at = editor->Aim();
            if (grab) {
                if (!editor->Held()) SaveDrag();
                else if (at) DragGrab(*at);
                return;
            }

            bool const pressed = editor->TakePress();
            // Nothing to pick on a magnified camera, which isn't where it sits on the canvas.
            std::vector<CameraConfig const*> cameras;
            if (at && previewMode != PreviewMode::Magnified && !MenuCameraGizmoAimed())
                for (auto const& camera : setup.cameras)
                    if (previewMode == PreviewMode::All || camera.name == selected) cameras.push_back(&camera);
            std::ranges::sort(cameras, DrawsBefore, [](auto camera) -> auto const& { return *camera; });
            std::vector<CanvasLayout::Area> areas;
            std::optional<size_t> current;
            for (auto camera : cameras) {
                if (camera->name == selected) current = areas.size();
                areas.push_back(CanvasLayout::Fit(camera->name == selected ? dragArea.value_or(camera->viewRect) : camera->viewRect));
            }
            auto const picked = at ? CanvasLayout::PickFrame(areas, current, at->x, at->y, editor->EdgeReach()) : std::nullopt;
            if (!picked) {
                ShowPreviewGrip("", std::nullopt);
                return;
            }
            std::string const name = cameras[picked->index]->name;
            ShowPreviewGrip(name, picked->grip);
            if (!pressed) return;
            SaveDrag();
            SelectWithRow(name);
            grab = Grab{picked->grip, areas[picked->index], *at};
        }

        void DragGrab(Vector2 at) {
            float const dx = at.x - grab->at.x, dy = at.y - grab->at.y;
            // Pulling the trigger shakes the hand.
            if (!grab->moved && std::max(std::abs(dx), std::abs(dy)) < .015f) return;
            grab->moved = true;
            if (grab->grip == CanvasLayout::Grip{} && grab->from == CanvasLayout::Area{})
                Report("This camera fills the canvas. Drag an edge or a corner to make it smaller first.");
            auto const area = CanvasLayout::Drag(grab->from, grab->grip, dx, dy);
            if (area == dragArea.value_or(grab->from)) return;
            DragTo(area);
            RefreshDisplay();
        }

        // Call before the selection or page changes: a drag or the handle saves to the selected camera.
        void StopMoving() {
            SaveDrag();
            if (!moving) return;
            moving = false;
            SetMenuCameraGizmo({});
            if (auto camera = CurrentCamera()) UpdateCameraPreview(Monitored(*camera));
            SyncOutputNow();
        }

        // moved: only the camera's area position or layer changed, so the output keeps its textures.
        bool ChangeCamera(std::function<void(CameraConfig&)> const& change, bool moved = false) {
            auto camera = UpdateCamera(selected, change);
            if (!camera) {
                Report("Camera changes could not be saved.");
                if (auto original = CurrentCamera()) UpdateCameraPreview(Monitored(*original));
                rebuild = true;
                return false;
            }
            auto it = std::ranges::find(setup.cameras, selected, &CameraConfig::name);
            if (it != setup.cameras.end()) *it = *camera;
            UpdateCameraPreview(Monitored(*camera));
            // Recordings and streams show the output even with the preview hidden.
            bool const inOutput = std::ranges::contains(CamerasFor(setup, {SceneType::Menu}), selected, &CameraConfig::name);
            if (inOutput && (!moved || !MoveMenuOutputCamera(*camera))) outputSync = .25f;
            Report("");
            return true;
        }

        // A running recording follows, also a source turned on or off.
        static void ApplyVolumes(Config const& c) {
            Recording::SetVolumes(c.audio ? c.gameVolume / 100.0f : 0, c.microphone ? c.microphoneVolume / 100.0f : 0);
        }

        void DragVolume(int Config::* volume, float value) {
            if (dragVolume != volume) SaveDrag();
            dragVolume = volume;
            dragPercent = int(std::lround(value));
            dragSettle = .25f;
            auto heard = config;
            heard.*volume = dragPercent;
            ApplyVolumes(heard);
        }

        void ChangeOutput(std::function<void(Config&)> const& change, bool refresh = false) {
            SaveDrag();
            auto const edited = UpdateConfig(change);
            if (!edited) {
                Report("Recording settings could not be saved.");
                ApplyVolumes(config);
                rebuild = true;
                return;
            }
            bool const resized = config.width != edited->width || config.height != edited->height || config.fps != edited->fps ||
                                 config.portrait != edited->portrait;
            bool const sync = resized || config.preview != edited->preview;
            // A running video keeps its size and frame rate, so it ends here and a new one can start.
            bool const saved = resized && ManualRecordingActive();
            if (saved) StopManualRecording();
            config = *edited;
            ApplyVolumes(config);
            if (sync) SyncOutputNow();
            Report(saved ? "Recording stopped, as the video size or frame rate changed; it is being saved." : "");
            rebuild |= refresh || saved;
        }

        void RemoveDialog() {
            if (!modal) return;
            auto dialog = modal->get_gameObject();
            // Finish restoring the parent canvas before destroying the dialog.
            if (dialog->get_activeSelf()) modal->HMUI::ModalView::Hide(false, nullptr);
            Object::Destroy(dialog);
            modal = nullptr;
        }

        Transform* CreateDialog() {
            RemoveDialog();
            modal = BSML::Lite::CreateModal(center, Vector2(0, 0), Vector2(94, 43), nullptr);
            return modal->get_transform();
        }

        void ShowDialog() {
            modal->Show();
            MoveCanvasesToUI(center);
        }

        void OpenDialog(StringW heading, bool input, StringW accept, std::function<bool(std::string const&)> submit) {
            auto root = CreateDialog();
            Label(root, heading, 4, .08f, .68f, .92f, .91f);
            HMUI::InputFieldView* field = nullptr;
            if (input) {
                field = BSML::Lite::CreateStringSetting(root, "Enter a name", "");
                Place(field->get_transform().cast<RectTransform>(), .09f, .41f, .91f, .63f);
            }
            auto error = Label(root, "", 3, .07f, .25f, .93f, .41f);
            Button(root, "Cancel", .16f, .08f, .47f, .27f, [this] { if (modal) modal->Hide(); });
            Button(root, accept, .53f, .08f, .84f, .27f, [this, field, error, submit = std::move(submit)] {
                if (submit(field ? static_cast<std::string>(field->get_text()) : std::string{})) {
                    RemoveDialog();
                } else {
                    error->set_text(field ? "Check the name or choose a different one." : "The camera could not be deleted.");
                }
            });
            ShowDialog();
        }

        struct CameraNameForm {
            RectTransform* panel;
            std::shared_ptr<std::string> name;
            HMUI::CurvedTextMeshPro* error;
        };

        CameraNameForm BuildCameraNameForm(Transform* root, StringW heading, std::string initial, char const* hint = nullptr) {
            auto panel = Panel(root, 0, 0, 1, 1);
            Label(panel, heading, 4, .08f, .82f, .92f, .96f);
            if (hint) Label(panel, hint, 3, .08f, .35f, .92f, .48f);
            auto error = Label(panel, "", 3, .07f, .22f, .93f, .35f);
            auto name = std::make_shared<std::string>(std::move(initial));
            BSML::parse_and_construct("<modal-keyboard/>", panel);
            auto keyboard = panel->GetComponentInChildren<BSML::ModalKeyboard*>(true);
            keyboard->modalView->dismissOnBlockerClicked = true;
            auto rename = [name, error](StringW text) {
                *name = Trim(text);
                error->set_text("");
            };
            auto field = BSML::Lite::CreateStringSetting(panel, "Enter a name", *name, rename);
            Place(field->get_transform().cast<RectTransform>(), .10f, .48f, .90f, .70f);
            field->_textView->set_richText(false);
            // The game's keyboard types straight into the field and can't cancel, so a button over it opens BSML's.
            field->_useGlobalKeyboard = false;
            auto cover = BSML::Lite::CreateImage(field, BSML::Utilities::ImageResources::GetWhitePixel());
            Place(cover->get_rectTransform().ptr(), 0, 0, 1, 1);
            cover->set_color(Color(0, 0, 0, 0));
            cover->set_raycastTarget(true);
            if (field->_clearSearchButton) field->_clearSearchButton->get_transform()->SetAsLastSibling();
            std::function<void()> openKeyboard = [this, name, keyboard] {
                keyboard->modalView->Show();
                keyboard->SetText(*name);
                MoveCanvasesToUI(center);
            };
            cover->get_gameObject()->AddComponent<UI::Button*>()->get_onClick()->AddListener(
                custom_types::MakeDelegate<Events::UnityAction*>(openKeyboard));
            keyboard->onEnter = [name, field, rename](StringW text) {
                rename(text);
                field->set_text(*name);
            };
            Button(root, "Cancel", .16f, .05f, .47f, .22f, [this] { if (modal) modal->Hide(); });
            return {panel, std::move(name), error};
        }

        void AddCameraWizard() {
            auto root = CreateDialog();
            auto form = BuildCameraNameForm(root, "Add camera · Name", "", "Leave blank to use the style name.");
            auto styleStep = Panel(root, 0, 0, 1, 1);
            styleStep->get_gameObject()->SetActive(false);

            Label(styleStep, "Add camera · Style", 4, .08f, .82f, .92f, .96f);
            auto saveError = Label(styleStep, "", 3, .07f, .22f, .93f, .35f);
            for (auto const& option : kStyles) {
                Button(styleStep, option.label, option.left, option.bottom, option.left + .38f, option.bottom + .14f,
                       [this, name = form.name, saveError, style = option.style] {
                    auto const highest = std::ranges::max_element(setup.cameras, {}, &CameraConfig::layer);
                    int const layer = highest == setup.cameras.end() ? 1 : int(std::min(1000ll, 1ll + highest->layer));
                    auto created = AddCamera(*name, style, layer);
                    if (!created) {
                        auto const error = name->empty() ? "" : CameraNameError(CheckCameraName(*name));
                        saveError->set_text(*error ? error : "The camera could not be saved.");
                        return;
                    }
                    RemoveDialog();
                    StopMoving();
                    selected = std::move(*created);
                    Report("");
                    RefreshAll();
                });
            }

            Button(form.panel, "Next", .53f, .05f, .84f, .22f, [form, styleStep, saveError] {
                auto const status = form.name->empty() ? CameraNameStatus::Available : CheckCameraName(*form.name);
                form.error->set_text(CameraNameError(status));
                if (status != CameraNameStatus::Available) return;
                saveError->set_text("");
                form.panel->get_gameObject()->SetActive(false);
                styleStep->get_gameObject()->SetActive(true);
            });
            Button(styleStep, "Edit name", .53f, .05f, .84f, .22f, [nameStep = form.panel, styleStep] {
                styleStep->get_gameObject()->SetActive(false);
                nameStep->get_gameObject()->SetActive(true);
            });
            ShowDialog();
        }

        void RenameSelected() {
            auto const oldName = selected;
            auto form = BuildCameraNameForm(CreateDialog(), "Rename camera", oldName);
            Button(form.panel, "Rename", .53f, .05f, .84f, .22f, [this, oldName, form] {
                auto const& name = *form.name;
                if (name.empty()) {
                    form.error->set_text("Enter a name.");
                    return;
                }
                if (name != oldName) {
                    auto const status = CheckCameraName(name);
                    if (status != CameraNameStatus::Available) {
                        form.error->set_text(CameraNameError(status));
                        return;
                    }
                }
                if (!RenameCamera(oldName, name)) {
                    form.error->set_text("The camera could not be renamed.");
                    return;
                }
                history.Rename(oldName, name);
                RemoveDialog();
                selected = name;
                Report("");
                RefreshAll();
            });
            ShowDialog();
        }

        void DeleteSelected() {
            auto const name = selected;
            OpenDialog("Delete " + name + "?", false, "Delete", [this, name](auto const&) {
                if (!DeleteCamera(name)) return false;
                Report("");
                RefreshAll();
                return true;
            });
        }

        void BuildCameraList() {
            rebuildList = false;
            RemovePanel(cameraListPanel);
            auto root = Panel(cameraListView->get_transform(), .05f, .10f, .95f, .88f);
            cameraListPanel = root->get_gameObject();
            auto moveDisplay = Button(root, "Move Display", .02f, .86f, .66f, .99f, [this] {
                displayRevealed = true;
                OpenPage(Page::Cameras, int(CameraTab::Display));
            });
            Hint(moveDisplay, "Set where the selected camera's picture sits on the canvas and how big it is.");
            std::vector<std::string> names;
            for (auto const& camera : setup.cameras) names.push_back(camera.name);
            auto const picked = std::ranges::find(setup.cameras, selected, &CameraConfig::name);
            bool const hasCamera = picked != setup.cameras.end();
            bool const soloSelected = previewMode != PreviewMode::All;
            auto solo = Button(root, soloSelected ? "Show All Cams" : "Show Selected Cam", .02f, 1, .66f, 1.13f, [this] {
                StopMoving();
                previewMode = previewMode == PreviewMode::All ? PreviewMode::Selected : PreviewMode::All;
                rebuildPreview = rebuildList = true;
            });
            solo->set_interactable(hasCamera);
            Hint(solo, soloSelected ? "Show all cameras in their recorded positions."
                                    : "Show only the selected camera at its size and position on the canvas.");
            if (hasCamera && soloSelected) {
                bool const magnified = previewMode == PreviewMode::Magnified;
                auto zoom = Button(root, "", .69f, 1, .82f, 1.13f, [this] {
                    StopMoving();
                    previewMode = previewMode == PreviewMode::Magnified ? PreviewMode::Selected : PreviewMode::Magnified;
                    rebuildPreview = rebuildList = true;
                });
                Hint(zoom, magnified ? "Restore the camera's size and position on the preview." : "Magnify the selected camera.");
                auto icon = Panel(zoom->get_transform(), .5f, .5f, .5f, .5f);
                icon->get_gameObject()->AddComponent<UI::LayoutElement*>()->set_ignoreLayout(true);
                icon->set_sizeDelta(Vector2(5.5f, 5.5f));
                // Match the curved button surface. A flat RawImage drifts away on the side panel.
                auto image = BSML::Lite::CreateImage(icon, Icons::Magnifier(magnified));
                Place(image->get_rectTransform().ptr(), 0, 0, 1, 1);
                image->set_raycastTarget(false);
            }
            cameraRows = List(Panel(root, .02f, .03f, .66f, .82f), names, hasCamera ? int(picked - setup.cameras.begin()) : -1, [this](int index) {
                if (index >= 0 && size_t(index) < setup.cameras.size()) Select(setup.cameras[index].name);
            });
            moveDisplay->set_interactable(hasCamera);
            Hint(Button(root, "Add", .69f, .69f, .99f, .83f, [this] { AddCameraWizard(); }), "Create a new camera.");
            auto rename = Button(root, "Rename", .69f, .52f, .99f, .66f, [this] { RenameSelected(); });
            rename->set_interactable(hasCamera);
            Hint(rename, "Rename the selected camera. Its scenes keep it.");
            auto remove = Button(root, "Delete", .69f, .35f, .99f, .49f, [this] { DeleteSelected(); });
            remove->set_interactable(hasCamera);
            Hint(remove, "Delete the selected camera and remove it from every scene.");

            std::string const layerHint = "Stacking order in the video. Higher layers draw on top of lower ones.";
            Hint(Label(root, "Layer", 3.2f, .69f, .22f, .99f, .32f), layerHint);
            for (int step : {-1, 1}) {
                auto button = Button(root, step < 0 ? "-" : "+", step < 0 ? .69f : .89f, .06f, step < 0 ? .79f : .99f, .20f, [this, step] {
                    if (auto camera = CurrentCamera())
                        // Clamped first: a file can hold INT_MAX, where adding would overflow.
                        ChangeCamera([layer = std::clamp(std::clamp(camera->layer, -1000, 1000) + step, -1000, 1000)](CameraConfig& c) {
                            c.layer = layer;
                        }, true);
                    ShowLayer();
                });
                button->set_interactable(hasCamera);
                Hint(button, layerHint);
            }
            layerText = Label(root, "", 3.6f, .79f, .06f, .89f, .20f);
            ShowLayer();

            Label(root, std::string("BeatCam v") + VERSION, 3, .02f, -.10f, .66f, -.01f)->set_color(Color(1, 1, 1, .5f));
            MoveCanvasesToUI(cameraListView.ptr());
        }

        void ShowLayer() {
            auto camera = CurrentCamera();
            if (layerText) layerText->set_text(camera ? std::to_string(camera->layer) : "-");
        }

        void BuildPreview() {
            rebuildPreview = false;
            moving = false;
            CloseCameraPreview();
            RemovePanel(previewPanel);
            previewOpen = true;
            previewPanel = OpenPreview(previewView->get_transform());
            ShowTitle();
        }

        // On this menu's screen, or on the avatar menu's while that is open. Returns the panel it is in.
        GameObject* OpenPreview(Transform* screen) {
            auto root = Panel(screen, -.06f, .03f, 1.06f, .97f);
            if (auto camera = CurrentCamera(); camera && previewMode != PreviewMode::All)
                OpenCameraPreview(root, config, {.cameras = {Monitored(*camera)}}, selected);
            else OpenCameraPreview(root, config, setup, selected);
            return root->get_gameObject();
        }

        // There is only one preview, so a menu closes it only while it is its own.
        void ClosePreview() {
            if (std::exchange(previewOpen, false)) CloseCameraPreview();
            if (editor) editor->Follow(nullptr);
        }

        void OpenAvatarSettings() {
            if (flow->get_isInTransition() || flow->get_childFlowCoordinator()) return;  // pressed again while it opens
            StopMoving();
            ClosePreview();
            if (AvatarMenu::Open(flow.ptr(), [this, owner = flow](Transform* screen) -> GameObject* {
                    return owner ? OpenPreview(screen) : nullptr;
                })) return;
            Report("Avatar Settings could not open. See BeatCam.log.");
            rebuildPreview = true;
        }

        void LimitRows(GameObject* rows, CameraConfig const& camera) {
            RowText(rows, "Follow limits (slider end = none)");
            for (auto const& axis : kAxes) {
                for (bool const isMin : {true, false}) {
                    std::string const hint = std::format("{} {} the camera follows your head to on this axis, in {}. None: no limit.",
                                                         isMin ? "Lowest" : "Highest", axis.step < 1 ? "position" : "angle",
                                                         axis.step < 1 ? "meters" : "degrees");
                    Range const& range = camera.smoothFollow.*axis.range;
                    float const none = isMin ? -axis.reach : axis.reach;
                    float const value = isMin ? range.min : range.max;
                    float const shown = std::isfinite(value) ? std::clamp(value, -axis.reach, axis.reach) : none;
                    int const digits = axis.step < 1 ? 1 : 0;
                    auto setting = BSML::Lite::CreateIncrementSetting(rows, std::string(axis.label) + (isMin ? " min" : " max"),
                        digits, axis.step, shown, -axis.reach, axis.reach, [this, axis, isMin](float v) {
                        constexpr float inf = std::numeric_limits<float>::infinity();
                        float const bound = isMin ? (v <= -axis.reach ? -inf : v) : (v >= axis.reach ? inf : v);
                        bool clamped = false;
                        ChangeCamera([&](CameraConfig& c) {
                            auto& r = c.smoothFollow.*axis.range;
                            // Keep min <= max; the follow code clamps between them.
                            if (isMin) r.min = std::min(bound, r.max);
                            else r.max = std::max(bound, r.min);
                            clamped = (isMin ? r.min : r.max) != bound;
                        });
                        if (clamped) rebuild = true;
                    });
                    setting->formatter = [none, digits](float v) -> StringW {
                        if (v == none) return "None";
                        return digits ? std::format("{:.1f}", v) : std::format("{:.0f}", v);
                    };
                    setting->UpdateState();
                    Hint(setting, hint);
                }
            }
        }

        void CameraPage(GameObject* rows) {
            // It is for all cameras, so it is there without one too.
            if (CameraTab(subTab[int(Page::Cameras)]) == CameraTab::Visibility)
                RowButton(rows, "Avatar Settings",
                          "Wear your Beat Saber avatar, and choose which parts of it the headset and the cameras show.",
                          [this] { OpenAvatarSettings(); }, true);
            auto const camera = CurrentCamera();
            if (!camera) {
                RowText(rows, "Add a camera to start.");
                return;
            }
            auto change = [this](auto modify) { ChangeCamera(modify); };
            auto toggle = [&](std::string const& label, std::string const& hint, bool current, auto modify) {
                Hint(BSML::Lite::CreateToggle(rows, label, current, [change, modify](bool value) {
                    change([=](CameraConfig& c) { modify(c, value); });
                }), hint);
            };
            auto number = [&](std::string const& label, std::string const& hint, float current, float step, float min, float max, auto modify) {
                Hint(BSML::Lite::CreateIncrementSetting(rows, label, step < 1 ? 2 : 0, step, current, min, max,
                    [change, modify](float value) { change([=](CameraConfig& c) { modify(c, value); }); }), hint);
            };
            auto choose = [&](char const* label, std::string const& hint, std::vector<std::string> names, size_t current, auto modify) {
                Choice(rows->get_transform(), label, hint, std::move(names), current, [change, modify](size_t i) {
                    change([=](CameraConfig& c) { modify(c, i); });
                });
            };
            bool const firstPerson = camera->type == CameraType::FirstPerson;
            switch (CameraTab(subTab[int(Page::Cameras)])) {
                case CameraTab::General: {
                    bool const attached = camera->type == CameraType::Attached;
                    std::vector<std::string> types{"First person", "Positionable"};
                    if (attached) types.emplace_back("Attached (positionable)");
                    Choice(rows->get_transform(), "Camera type",
                           "First person follows your head. Positionable stays where you place it.", std::move(types),
                           firstPerson ? 0 : attached ? 2 : 1, [this, attached](size_t i) {
                        if (i > 1) return;
                        if (ChangeCamera([i](CameraConfig& c) { c.type = i == 0 ? CameraType::FirstPerson : CameraType::Positionable; }) && attached)
                            rebuild = true;  // without the Attached option
                    });
                    number("Field of view", "How wide the camera sees, in degrees. Orthographic cameras use it as the view size.",
                           camera->fov, 1, 1, 179, [](auto& c, auto v) { c.fov = v; });
                    toggle("Orthographic", "Flat view without perspective: far objects don't get smaller.",
                           camera->orthographic, [](auto& c, auto v) { c.orthographic = v; });
                    number("Near clip (m)", "Anything closer than this is not drawn. 0 or less uses the game's own value.",
                           camera->nearZ, .05f, -1, std::max(.05f, std::min(20.0f, camera->farZ - .05f)),  // stays before the far clip
                           [](auto& c, auto v) { c.nearZ = v; });
                    static constexpr float distances[]{100, 250, 500, 5000};
                    std::vector<std::string> farNames{"100", "250", "500", "5000"};
                    size_t const far = size_t(std::ranges::find(distances, camera->farZ) - std::begin(distances));
                    if (far == std::size(distances)) farNames.push_back(std::format("{:g}", camera->farZ));
                    choose("Far clip (m)", "Anything farther than this is not drawn.", std::move(farNames), far, [](auto& c, size_t i) {
                        if (i < std::size(distances)) c.farZ = distances[i];
                    });
                    break;
                }
                case CameraTab::Placement: {
                    if (!firstPerson) {
                        RowButton(rows, moving ? "Stop moving" : "Move camera",
                                  moving ? "Hide the handle. The pose is already saved."
                                         : "Shows a handle at the camera. Aim at it and hold the trigger to drag it.", [this] {
                            if (moving) {
                                StopMoving();
                                Report("");
                                rebuild = true;
                                return;
                            }
                            moving = true;
                            Report("Aim at the camera and hold the trigger.");
                            SetMenuCameraGizmo([this](Pose pose) {
                                if (ChangeCamera([pose](CameraConfig& c) { SavePose(c, pose); })) Report("Camera pose saved.");
                                if (page == Page::Cameras && CameraTab(subTab[int(Page::Cameras)]) == CameraTab::Placement) rebuild = true;
                            });
                            rebuild = true;  // relabel the button
                        });
                    }
                    char const* positions[]{"Position X (m)", "Position Y (m)", "Position Z (m)"};
                    char const* rotations[]{"Rotation X", "Rotation Y", "Rotation Z"};
                    char const* directions[]{"left and right", "up and down", "forward and back"};
                    char const* turns[]{"Tilts the camera up or down", "Turns the camera left or right", "Rolls the camera sideways"};
                    for (int i = 0; i < 3; ++i)
                        number(positions[i],
                               std::format("Moves the camera {}{}, in meters.", directions[i], firstPerson ? " from your head" : ""),
                               camera->targetPos[i], .1f, -1000, 1000, [i](auto& c, auto v) { c.targetPos[i] = v; });
                    for (int i = 0; i < 3; ++i)
                        number(rotations[i], std::format("{}, in degrees.", turns[i]),
                               camera->targetRot[i], 1, -360, 360, [i](auto& c, auto v) { c.targetRot[i] = v; });
                    if (!firstPerson)
                        toggle("From origin", "On: movement script positions are world positions (turning with the track on 360° levels with Follow 360). Off: they add to this placement.",
                               camera->movement.fromOrigin, [](auto& c, auto v) { c.movement.fromOrigin = v; });
                    break;
                }
                case CameraTab::Display: {
                    struct Control {
                        char const* label;
                        char const* hint;
                    };
                    constexpr Control controls[]{
                        {"X", "Left edge of this camera's picture on the canvas. 0 is the left side."},
                        {"Y", "Bottom edge of this camera's picture on the canvas. 0 is the bottom."},
                        {"Width", "Width of this camera's picture. 1 is the full canvas."},
                        {"Height", "Height of this camera's picture. 1 is the full canvas."}};
                    for (int i = 0; i < 4; ++i) {
                        // 0 to 1 in hundredths; RefreshDisplay sets where X and Y end.
                        auto setting = BSML::Lite::CreateSliderSetting(rows, controls[i].label, .01f, 0, 0, 1, .5f, true, {0, 0}, [this, i](float v) {
                            auto camera = CurrentCamera();
                            if (refreshingDisplay || !camera) return;
                            auto const a = CanvasLayout::Fit(dragArea.value_or(camera->viewRect));
                            DragTo(i >= 2 ? CanvasLayout::Resize(a, i == 2 ? v : a.width, i == 3 ? v : a.height)
                                          : CanvasLayout::Move(a, i == 0 ? v : a.x, i == 1 ? v : a.y));
                            dragSettle = .25f;
                            // A size moves where X and Y end, and a value past an edge snaps back.
                            if (i >= 2 || (i == 0 ? dragArea->x : dragArea->y) != v) RefreshDisplay();
                        });
                        Hint(setting, controls[i].hint);
                        displayControls[i] = setting;
                    }
                    RefreshDisplay();
                    break;
                }
                case CameraTab::Visibility:
                    choose("Walls", "Transparent shows only the walls' frames.", {"Visible", "Transparent", "Hidden"},
                           size_t(camera->visible.walls), [](auto& c, size_t i) { c.visible.walls = WallVisibility(i); });
                    choose("Notes", "Custom notes currently looks the same as Visible.", {"Hidden", "Visible", "Custom notes"},
                           size_t(camera->visible.notes), [](auto& c, size_t i) { c.visible.notes = NoteVisibility(i); });
                    toggle("Exclude Avatars", "Prevent this camera from seeing any avatars or avatar parts.", camera->visible.excludeAvatars,
                           [](auto& c, auto v) { c.visible.excludeAvatars = v; });
                    toggle("Sabers", "Show the sabers.", camera->visible.sabers, [](auto& c, auto v) { c.visible.sabers = v; });
                    toggle("Debris", "Show the halves of cut notes.", camera->visible.debris, [](auto& c, auto v) { c.visible.debris = v; });
                    toggle("Cut particles", "Show the sparks when a note is cut.", camera->visible.cutParticles,
                           [](auto& c, auto v) { c.visible.cutParticles = v; });
                    toggle("Game UI", "Show the in-game UI, such as score and combo.", camera->visible.ui,
                           [](auto& c, auto v) { c.visible.ui = v; });
                    toggle("Floor", "Show the floor and the platform you stand on.", camera->visible.floor,
                           [](auto& c, auto v) { c.visible.floor = v; });
                    toggle("Everything else", "Show the environment and anything not listed above.", camera->visible.everythingElse,
                           [](auto& c, auto v) { c.visible.everythingElse = v; });
                    break;
                case CameraTab::Smoothing:
                    // Only the settings the camera's type uses (see UpdateView).
                    if (camera->type == CameraType::Positionable) {
                        toggle("Follow 360° levels", "On 360° and 90° levels, turn the camera along with the track.",
                               camera->follow360.enabled, [](auto& c, auto v) { c.follow360.enabled = v; });
                        number("360° smoothing", "How quickly the camera turns with the track. Higher is faster.",
                               camera->follow360.smoothing, .5f, 0, 100, [](auto& c, auto v) { c.follow360.smoothing = v; });
                        break;
                    }
                    if (firstPerson) {
                        number("Position smoothing", "How quickly the camera catches up when your head moves. Lower is smoother.",
                               camera->smoothFollow.position, .5f, 0, 100, [](auto& c, auto v) { c.smoothFollow.position = v; });
                        number("Rotation smoothing", "How quickly the camera catches up when your head turns. Lower is smoother.",
                               camera->smoothFollow.rotation, .5f, 0, 100, [](auto& c, auto v) { c.smoothFollow.rotation = v; });
                    }
                    toggle("Pivoting offset", "On: the position offset turns with your head. Off: it keeps the world's directions.",
                           camera->smoothFollow.pivotingOffset, [](auto& c, auto v) { c.smoothFollow.pivotingOffset = v; });
                    if (firstPerson) LimitRows(rows, *camera);
                    break;
            }
        }

        // The page is not rebuilt, so the toggle keeps its animation.
        void SceneToggle(GameObject* rows, std::string const& label, std::string const& hint, bool custom,
                         std::string const& key, bool assigned) {
            Hint(BSML::Lite::CreateToggle(rows, label, assigned, [this, custom, key](bool value) {
                if (SetSceneCamera(custom, key, selected, value)) {
                    Report("");
                    setup.scenes = LoadScenes();
                    if (key == (custom ? SelectedCustomScene() : "Menu")) SyncOutputNow();  // a scene the menu output shows
                } else {
                    Report("Scene assignment could not be saved.");
                    Refresh();
                }
            }), hint);
        }

        void ScenesPage(GameObject* rows) {
            auto const camera = CurrentCamera();
            auto const& scenes = setup.scenes;
            if (SceneTab(subTab[int(Page::Scenes)]) == SceneTab::Scenes) {
                if (!camera) {
                    RowText(rows, "Add a camera to start.");
                    return;
                }
                for (auto const& [label, type, hint] : kScenes) {
                    auto const it = scenes.scenes.find(type);
                    SceneToggle(rows, label, hint, false, kSceneNames[int(type)],
                                it != scenes.scenes.end() && std::ranges::contains(it->second, camera->name));
                }
                RowText(rows, "An empty scene uses the next one: 360° > Playing > Menu.");
                RowText(rows, "An empty Menu shows every camera.");
                return;
            }

            std::vector<std::string> activeLabels{"Automatic"};
            std::vector<std::string> activeKeys{""};
            for (auto const& entry : scenes.customScenes) {
                activeLabels.push_back(entry.first);
                activeKeys.push_back(entry.first);
            }
            size_t const active = size_t(std::ranges::find(activeKeys, SelectedCustomScene()) - activeKeys.begin());
            Choice(rows->get_transform(), "Active scene",
                   "Automatic picks Menu, Playing or 360° by what you're doing. A custom scene uses its cameras everywhere until the game restarts.",
                   std::move(activeLabels), active < activeKeys.size() ? active : 0, [this, activeKeys](size_t i) {
                SelectCustomScene(activeKeys[i]);
                SyncOutputNow();
            });
            RowButton(rows, "Add custom scene", "Create a named group of cameras that you can switch to.", [this] {
                OpenDialog("Add custom scene", true, "Add", [this](auto const& name) {
                    if (!AddCustomScene(name)) return false;
                    Refresh();
                    return true;
                });
            });
            if (scenes.customScenes.empty()) {
                RowText(rows, "No custom scenes yet.");
                return;
            }
            if (!camera) return;
            for (auto const& [key, cameras] : scenes.customScenes)
                SceneToggle(rows, key, "Use this camera while this custom scene is active.", true, key,
                            std::ranges::contains(cameras, camera->name));
        }

        void CanvasPage(GameObject* rows) {
            std::vector<std::string> names;
            for (auto const& size : CanvasLayout::kSizes) names.emplace_back(size.name);
            auto const current = size_t(std::ranges::find(CanvasLayout::kSizes, config.height, &CanvasLayout::Size::height) - CanvasLayout::kSizes.begin());
            Choice(rows->get_transform(), "Resolution",
                   "The 16:9 screen BeatCam's cameras are laid out on. BeatCam's videos and the headset's recorder and streams "
                   "show it. Camera positions and sizes keep their place at every resolution. Higher is sharper but costs more performance.",
                   std::move(names), current, [this](size_t i) {
                if (i >= CanvasLayout::kSizes.size()) return;
                ChangeOutput([size = CanvasLayout::kSizes[i]](Config& c) { c.width = size.width; c.height = size.height; }, true);
                rebuildPreview = true;
            });
            constexpr std::array rates{30, 60};
            std::vector<std::string> frameRates;
            for (int rate : rates) frameRates.push_back(std::to_string(rate) + " FPS");
            auto const rate = size_t(std::ranges::find(rates, config.fps) - rates.begin());
            if (rate == rates.size()) frameRates.push_back(std::to_string(config.fps) + " FPS");
            Choice(rows->get_transform(), "Frame rate",
                   "How often the cameras draw, for BeatCam's videos and the headset's recorder and streams. 60 is smoother "
                   "but costs more performance.",
                   std::move(frameRates), rate, [this, rates](size_t i) {
                if (i < rates.size()) ChangeOutput([fps = rates[i]](Config& c) { c.fps = fps; }, true);
            });
            // Frames are evenly spaced only when the headset draws a whole number of its frames per video frame.
            if (int const hz = int(std::lround(XrCapture::RefreshRate())); hz > 0 && hz % config.fps != 0)
                RowText(rows, std::format("Your headset runs at {} Hz, so {} FPS will be slightly uneven. {}", hz, config.fps,
                                          config.fps == 60 ? "120 Hz makes 60 FPS smooth." : "90 or 120 Hz makes 30 FPS smooth."));
            if (config.width >= 1920 && config.fps >= 60)
                RowText(rows, "High resolution at 60 FPS or more may drop headset frames.");
            Hint(BSML::Lite::CreateToggle(rows, "Portrait", config.portrait, [this](bool value) {
                ChangeOutput([=](Config& c) { c.portrait = value; }, true);
                rebuildPreview = true;
            }), "If you are going to record or stream in portrait (9:16), toggle this mode on. Anything inside both the yellow "
                "lines is seen and anything outside isn't.\n\nNote: The Recording tabs record button will record in portrait "
                "mode with this setting toggled.");
            if (config.portrait)
                RowText(rows, "Portrait shows about a third of the canvas, so 1440p looks sharpest.");
            auto reset = BSML::Lite::CreateUIButton(rows, "Reset all settings to default", [this] { ResetAll(); });
            // BSML buttons are 30 wide, which cuts this label off.
            reset->GetComponent<UI::LayoutElement*>()->set_preferredWidth(56);
            Hint(reset, "Every BeatCam setting back to a fresh install: one Main camera, the default scenes and recording "
                        "settings. Movement scripts stay.");
        }

        void ResetAll() {
            OpenDialog("Reset all settings? Your cameras and custom scenes are removed.", false, "Reset", [this](auto const&) {
                StopMoving();
                if (ManualRecordingActive()) StopManualRecording();
                bool const ok = ResetConfig() & ResetCameraSetup();  // both, even if one fails
                selected.clear();  // Refresh selects the default camera
                history = {};
                RefreshAll();
                Report(ok ? "All settings were reset to default." : "Some settings could not be reset. See BeatCam.log.");
                return true;
            });
        }

        void RecordingPage(GameObject* rows) {
            bool const recording = ManualRecordingActive();
            // The button does what its label says: one that reads Stop never starts a recording that ended on
            // its own (an encoder error) since the page was built. "PlayButton" is the game's blue button.
            auto record = BSML::Lite::CreateUIButton(rows, recording ? "Stop Recording" : "Start Recording", "PlayButton", [this, recording] {
                SaveDrag();  // a new recording reads its volumes from the file
                if (recording) {
                    if (ManualRecordingActive()) {
                        StopManualRecording();
                        Report("Recording stopped; the video is being saved.");
                    } else {
                        Report("The recording had already stopped. See BeatCam.log.");
                    }
                } else if (CamerasFor(setup, {SceneType::Menu}).empty()) {
                    Report("No camera is in the Menu scene, so there is nothing to record.");
                } else {
                    Report(StartManualRecording() ? "Recording. It keeps going through songs and menus until you stop it here."
                                                  : "The recording could not start.");
                }
                rebuild = true;  // relabel the button
            });
            record->get_gameObject()->AddComponent<UI::LayoutElement*>()->set_preferredHeight(8);
            Hint(record, recording ? "Finish and save the video."
                                   : "Record BeatCam's view from now on, in menus and songs, until you press Stop Recording.");
            if (config.portrait) RowText(rows, "Portrait mode is on, will record in portrait.");
            switch (RecordingTab(subTab[int(Page::Recording)])) {
                case RecordingTab::Video: {
                    Hint(BSML::Lite::CreateToggle(rows, "Record songs", config.enabled, [this](bool value) {
                        ChangeOutput([=](Config& c) { c.enabled = value; });
                    }), "Record a video of every song you play, saved to " + config.outputDir + ".");
                    Hint(BSML::Lite::CreateIncrementSetting(rows, "Bitrate (Mbps)", 1, .5f, float(config.bitrate) / 1'000'000, 1, 40,
                        [this](float value) { ChangeOutput([=](Config& c) { c.bitrate = int(value * 1'000'000); }); }),
                         "Video quality. Higher looks better but makes bigger files.");
                    break;
                }
                case RecordingTab::Audio: {
                    Hint(BSML::Lite::CreateToggle(rows, "Record game audio", config.audio, [this](bool value) {
                        ChangeOutput([=](Config& c) { c.audio = value; });
                    }), "Include the game's sound in the video.");
                    Hint(BSML::Lite::CreateSliderSetting(rows, "Game volume (%)", 5, float(config.gameVolume), 0, 100, .5f, [this](float value) {
                        DragVolume(&Config::gameVolume, value);
                    }), "How loud the game is in the video. Lower it if your voice gets drowned out.");
                    auto const access = Microphone::GetAccess();
                    bool const patched = access != Microphone::Access::NotPatched;
                    auto microphone = BSML::Lite::CreateToggle(rows, "Enable Microphone", config.microphone && patched, [this](bool value) {
                        if (value && Microphone::GetAccess() == Microphone::Access::NotAllowed) Microphone::RequestAccess();
                        ChangeOutput([=](Config& c) { c.microphone = value; }, true);
                    });
                    Hint(microphone, "Mix your voice into BeatCam's videos. The Quest recorder and streaming apps record your microphone on their own.");
                    Hint(BSML::Lite::CreateSliderSetting(rows, "Microphone volume (%)", 10, float(config.microphoneVolume), 0, 400, .5f, [this](float value) {
                        DragVolume(&Config::microphoneVolume, value);
                    }), "How loud your voice is in the video. The headset mic is quiet, so over 100% boosts it.");
                    if (!patched) {
                        microphone->toggle->set_interactable(false);
                        RowText(rows, "Beat Saber isn't patched with microphone access. Patch it again in MBF with microphone access turned on.");
                    } else if (access == Microphone::Access::NotAllowed && config.microphone) {
                        RowText(rows, "Allow microphone access when the headset asks, or in the Quest's app permissions.");
                    }
                    break;
                }
                case RecordingTab::Preview:
                    Choice(rows->get_transform(), "World preview",
                           "A screen in the world showing the video output. 'Menus and songs' keeps it while you play.",
                           {"Hidden", "Menus", "Menus and songs"}, size_t(config.preview),
                           [this](size_t i) { ChangeOutput([=](Config& c) { c.preview = PreviewVisibility(i); }); });
                    break;
            }
        }

        void ScriptsPage(GameObject* rows) {
            // A spacer brings the button to the middle of the page.
            Panel(rows->get_transform(), 0, 0, 1, 1)->get_gameObject()->AddComponent<UI::LayoutElement*>()->set_preferredHeight(20);
            auto enter = BSML::Lite::CreateUIButton(rows, "Enter Movement Script Studio", "PlayButton", [this] {
                StopMoving();
                if (!Studio::Enter(flow.ptr(), [this, owner = flow] { if (owner) RefreshAll(); }))
                    Report("The studio could not open. See BeatCam.log.");
            });
            auto layout = enter->GetComponent<UI::LayoutElement*>();
            if (!layout) layout = enter->get_gameObject()->AddComponent<UI::LayoutElement*>();
            layout->set_preferredWidth(80);
            layout->set_preferredHeight(12);
            Hint(enter, "Opens the movement script studio in the game's Default Environment.");
        }

        void BuildShell() {
            tabSize = StockSettingsTabSize();
            auto root = Panel(center, 0, 0, 1, 1);
            BSML::parse_and_construct(kPageTabs, root);
            tabs = root->GetComponentInChildren<BSML::TabSelector*>();
            SizeTopTabs(tabs.ptr(), tabSize);
            for (auto tab : tabs->tabs)
                Place(tab->get_transform().cast<RectTransform>(), .07f, .08f, .93f, .83f);
            std::function<void(UnityW<HMUI::SegmentedControl>, int)> onSelect = [this](auto, int index) {
                if (page == Page(index)) return;
                StopMoving();
                page = Page(index);
                Report("");
                rebuild = true;
            };
            tabs->textSegmentedControl->add_didSelectCellEvent(
                custom_types::MakeDelegate<System::Action_2<UnityW<HMUI::SegmentedControl>, int>*>(onSelect));
            statusText = Label(root, status, 3.1f, .07f, .02f, .93f, .075f);
        }

        void Build() {
            rebuild = false;
            if (!tabs) BuildShell();
            RemoveDialog();
            RemovePanel(centerContent);
            for (auto& control : displayControls) control.clear();
            auto body = Panel(tabs->tabs[int(page)]->get_transform(), 0, 0, 1, 1);
            centerContent = body->get_gameObject();
            RectTransform* area = body;
            if (auto names = SubTabs(page, displayRevealed); !names.empty()) {
                float const height = std::max(4.5f, tabSize.y * .7f);
                SubTabBar(body, std::move(names), height, subTab[int(page)], [this](int index) {
                    if (subTab[int(page)] == index) return;
                    StopMoving();
                    subTab[int(page)] = index;
                    Report("");
                    rebuild = true;
                });
                area = Panel(body, 0, 0, 1, 1);
                area->set_offsetMax(Vector2(0, -(height + 1.5f - kSubTabRaise)));
            }
            auto rows = SettingsRows(area);
            switch (page) {
                case Page::Cameras: CameraPage(rows); break;
                case Page::Scenes: ScenesPage(rows); break;
                case Page::Canvas: CanvasPage(rows); break;
                case Page::Recording: RecordingPage(rows); break;
                case Page::Scripts: ScriptsPage(rows); break;
            }
            MoveCanvasesToUI(center);
        }
    };

    void MoveCanvasesToUI(Component* root) {
        for (auto canvas : root->GetComponentsInChildren<Canvas*>(true))
            if (auto go = canvas->get_gameObject(); go->get_layer() == 0) go->set_layer(Layer::UI);
    }

    void Register() {
        BSML::Register::RegisterMainMenuFlowCoordinator("BeatCam", "Third-person camera recording", csTypeOf(SettingsFlow*));
    }
}

namespace BeatCam {
    void SettingsView::LateUpdate() {
        if (!menu || !menu->active) return;
        try {
            if ((menu->dragArea || menu->dragVolume) && !menu->grab && (menu->dragSettle -= Time::get_unscaledDeltaTime()) < 0) menu->SaveDrag();
            if (menu->outputSync >= 0 && (menu->outputSync -= Time::get_unscaledDeltaTime()) < 0) menu->SyncOutputNow();
            // The preview first: it resets the move handle that the center's button shows.
            if (menu->rebuildPreview) menu->BuildPreview();
            if (menu->rebuildList) menu->BuildCameraList();
            if (menu->rebuild) menu->Build();
            menu->UpdateEditor();
        } catch (std::exception const& error) {
            ERROR("Could not build the BeatCam settings: {}", error.what());
            menu->Report("BeatCam settings could not be displayed.");
        }
    }

    void SettingsView::OnDestroy() {
        CloseCameraPreview();
        if (menu && menu->cameraListView) Object::Destroy(menu->cameraListView->get_gameObject());
        if (menu && menu->previewView) Object::Destroy(menu->previewView->get_gameObject());
        delete menu;
        menu = nullptr;
        auto method = il2cpp_utils::il2cpp_type_check::MetadataGetter<&HMUI::ViewController::OnDestroy>::methodInfo();
        cordl_internals::RunMethodRethrow<void, false>(this, method);
    }

    void SettingsFlow::DidActivate(bool firstActivation, bool, bool) {
        if (firstActivation) {
            set_showBackButton(true);
            SetTitle("BeatCam", HMUI::ViewController::AnimationType::In);
            view = BSML::Helpers::CreateViewController<SettingsView*>();
            auto cameraList = BSML::Helpers::CreateViewController();
            auto preview = BSML::Helpers::CreateViewController();
            view->menu = new Settings::Menu{view->get_transform(), cameraList, preview};
            view->menu->flow = this;
            ProvideInitialViewControllers(view, preview, cameraList, nullptr, nullptr);
        }
        view->menu->active = true;
        view->menu->RefreshAll();
    }

    void SettingsFlow::DidDeactivate(bool, bool) {
        if (view && view->menu) {
            view->menu->SaveDrag();
            if (view->menu->outputSync >= 0) view->menu->SyncOutputNow();
            view->menu->active = false;
            view->menu->ClosePreview();
        }
    }

    void SettingsFlow::BackButtonWasPressed(HMUI::ViewController*) {
        _parentFlowCoordinator->DismissFlowCoordinator(this, HMUI::ViewController::AnimationDirection::Horizontal, nullptr, false);
    }
}
