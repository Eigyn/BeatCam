#include "Settings.hpp"

#include <algorithm>
#include <array>
#include <exception>
#include <functional>
#include <string>
#include <string_view>

#include "CameraStore.hpp"
#include "Config.hpp"
#include "HMUI/FlowCoordinator.hpp"
#include "HMUI/ViewController.hpp"
#include "SpectatorCamera.hpp"
#include "TMPro/TextAlignmentOptions.hpp"
#include "TMPro/TextOverflowModes.hpp"
#include "UnityEngine/RectTransform.hpp"
#include "UnityEngine/UI/LayoutElement.hpp"
#include "bsml/shared/BSML-Lite.hpp"
#include "bsml/shared/BSML.hpp"
#include "bsml/shared/Helpers/creation.hpp"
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
    namespace {
        enum class Page { Cameras, Scenes, Output };
        enum class CameraPage { Lens, Placement, Visibility, Follow };

        void Place(RectTransform* rect, float x0, float y0, float x1, float y1) {
            rect->set_anchorMin(Vector2(x0, y0));
            rect->set_anchorMax(Vector2(x1, y1));
            rect->set_offsetMin(Vector2(0, 0));
            rect->set_offsetMax(Vector2(0, 0));
        }

        RectTransform* Panel(Transform* parent, float x0, float y0, float x1, float y1) {
            auto go = GameObject::New_ctor("BeatCam Panel", ArrayW<System::Type*>({static_cast<System::Type*>(csTypeOf(RectTransform*))}));
            auto rect = go->GetComponent<RectTransform*>();
            rect->SetParent(parent, false);
            Place(rect, x0, y0, x1, y1);
            return rect;
        }

        UI::Button* Button(Transform* parent, StringW text, float x0, float y0, float x1, float y1,
                           std::function<void()> onClick) {
            auto button = BSML::Lite::CreateUIButton(parent, text, std::move(onClick));
            Place(button->get_transform().cast<RectTransform>(), x0, y0, x1, y1);
            return button;
        }

        HMUI::CurvedTextMeshPro* Label(Transform* parent, StringW value, float size, float x0, float y0, float x1, float y1) {
            auto text = BSML::Lite::CreateText(parent, value, TMPro::FontStyles::Normal, size);
            Place(text->get_rectTransform().ptr(), x0, y0, x1, y1);
            text->set_alignment(TMPro::TextAlignmentOptions::Center);
            text->set_overflowMode(TMPro::TextOverflowModes::Ellipsis);
            text->set_richText(false);
            text->set_raycastTarget(false);
            return text;
        }

        void RowText(GameObject* container, StringW value) {
            auto text = BSML::Lite::CreateText(container, value, TMPro::FontStyles::Normal, 3.1f);
            text->set_richText(false);
            auto layout = text->get_gameObject()->AddComponent<UI::LayoutElement*>();
            layout->set_preferredHeight(7);
        }

        void Choice(Transform* parent, StringW label, std::vector<std::string> options, size_t current,
                    std::function<void(size_t)> onPick, bool fillPanel = false) {
            if (options.empty()) return;
            auto values = std::make_shared<std::vector<std::string>>(std::move(options));
            std::vector<std::string_view> labels(values->begin(), values->end());
            auto dropdown = BSML::Lite::CreateDropdown(parent, label, labels[std::min(current, labels.size() - 1)], labels,
                                                       [values, onPick = std::move(onPick)](StringW item) {
                auto it = std::ranges::find(*values, static_cast<std::string>(item));
                if (it != values->end()) onPick(size_t(it - values->begin()));
            });
            if (fillPanel) Place(dropdown->get_transform()->get_parent().cast<RectTransform>(), 0, 0, 1, 1);
        }

        struct SceneChoice {
            std::string label;
            std::string key;
            bool custom;
            std::vector<std::string> cameras;
        };

        void SavePose(CameraConfig& camera, Pose pose) {
            auto const r = pose.rotation.get_eulerAngles();
            std::ranges::copy(std::array{pose.position.x, pose.position.y, pose.position.z}, camera.targetPos);
            std::ranges::copy(std::array{r.x, r.y, r.z}, camera.targetRot);
        }
    }

    struct Menu {
        Transform* center;
        SafePtrUnity<HMUI::ViewController> side;
        SafePtrUnity<GameObject> centerContent, sideContent;
        SafePtrUnity<HMUI::CurvedTextMeshPro> statusText;
        SafePtrUnity<BSML::ModalView> modal;
        CameraSetup setup;
        Config config;
        Page page = Page::Cameras;
        CameraPage cameraPage = CameraPage::Lens;
        std::string selected;
        std::string scene;
        bool customScene = false;
        bool active = false;
        bool rebuild = true;
        bool moving = false;
        std::string status;

        CameraConfig const* CurrentCamera() const {
            auto it = std::ranges::find(setup.cameras, selected, &CameraConfig::name);
            return it == setup.cameras.end() ? nullptr : &*it;
        }

        void Report(std::string message) {
            status = std::move(message);
            if (statusText) statusText->set_text(status);
        }

        void Reload(bool syncOutput) {
            config = LoadConfig();
            setup = LoadCameraSetup();
            if (!CurrentCamera()) selected = setup.cameras.empty() ? "" : setup.cameras.front().name;
            if (syncOutput) SyncMenuOutput(config, setup);
        }

        void Refresh(bool syncOutput) {
            Reload(syncOutput);
            rebuild = true;
        }

        bool ChangeCamera(std::function<void(CameraConfig&)> const& change) {
            auto camera = UpdateCamera(selected, change);
            if (!camera) {
                Report("Camera changes could not be saved.");
                if (auto original = CurrentCamera()) UpdateCameraPreview(*original);
                rebuild = true;
                return false;
            }
            auto it = std::ranges::find(setup.cameras, selected, &CameraConfig::name);
            if (it != setup.cameras.end()) *it = *camera;
            UpdateCameraPreview(*camera);
            if (config.preview != PreviewVisibility::Hidden) SyncMenuOutput(config, setup);
            Report("");
            return true;
        }

        void ChangeOutput(std::function<void(Config&)> const& change, bool refresh = false) {
            auto edited = LoadConfig();
            change(edited);
            if (!SaveConfig(edited)) {
                Report("Output settings could not be saved.");
                rebuild = true;
                return;
            }
            bool const sync = config.preview != edited.preview || config.width != edited.width ||
                              config.height != edited.height || config.fps != edited.fps;
            config = edited;
            if (sync) SyncMenuOutput(config, setup);
            Report("");
            rebuild = refresh;
        }

        void OpenDialog(StringW heading, StringW initial, bool input, StringW accept,
                        std::function<bool(std::string const&)> submit) {
            if (modal) Object::Destroy(modal->get_gameObject());
            modal = BSML::Lite::CreateModal(center, Vector2(0, 0), Vector2(94, 43), nullptr);
            auto root = modal->get_transform();
            Label(root, heading, 4, .08f, .68f, .92f, .91f);
            HMUI::InputFieldView* field = nullptr;
            if (input) {
                field = BSML::Lite::CreateStringSetting(root, "Enter a name", initial);
                Place(field->get_transform().cast<RectTransform>(), .09f, .41f, .91f, .63f);
            }
            auto error = Label(root, "", 3, .07f, .25f, .93f, .41f);
            Button(root, "Cancel", .16f, .08f, .47f, .27f, [this] { if (modal) modal->Hide(); });
            Button(root, accept, .53f, .08f, .84f, .27f, [this, field, error, submit = std::move(submit)] {
                if (submit(field ? static_cast<std::string>(field->get_text()) : std::string{})) {
                    if (modal) modal->Hide();
                } else {
                    error->set_text(field ? "Check the name or choose a different one." : "The camera could not be deleted.");
                }
            });
            modal->Show();
        }

        void NameCamera(bool rename) {
            auto const oldName = selected;
            OpenDialog(rename ? "Rename camera" : "Add camera", rename ? oldName : "", true, rename ? "Rename" : "Add",
                       [this, rename, oldName](auto const& name) {
                if (!(rename ? RenameCamera(oldName, name) : AddCamera(name))) return false;
                selected = name;
                cameraPage = CameraPage::Lens;
                Report("");
                Refresh(true);
                return true;
            });
        }

        void DeleteSelected() {
            auto const name = selected;
            OpenDialog("Delete " + name + "?", "", false, "Delete", [this, name](auto const&) {
                if (!DeleteCamera(name)) return false;
                Report("");
                Refresh(true);
                return true;
            });
        }

        void CameraPanel() {
            auto root = Panel(side->get_transform(), .04f, .06f, .96f, .94f);
            sideContent = root->get_gameObject();
            auto const camera = CurrentCamera();
            auto selection = Panel(root, .06f, .82f, .94f, .96f);
            if (camera) {
                std::vector<std::string> names;
                for (auto const& entry : setup.cameras) names.push_back(entry.name);
                size_t const index = size_t(std::ranges::find(names, selected) - names.begin());
                Choice(selection, "Camera", names, index, [this, names](size_t picked) {
                    selected = names[picked];
                    Report("");
                    rebuild = true;
                }, true);
            }
            Button(root, "Add", .06f, .72f, .32f, .82f, [this] { NameCamera(false); });
            if (!camera) {
                Label(root, "Add a camera to start.", 3.6f, .08f, .35f, .92f, .66f);
                return;
            }
            Button(root, "Rename", .37f, .72f, .63f, .82f, [this] { NameCamera(true); });
            Button(root, "Delete", .68f, .72f, .94f, .82f, [this] { DeleteSelected(); });

            auto sideRect = side->get_rectTransform()->get_rect();
            float const relativeHeight = sideRect.height > 0 ? .92f * sideRect.width / (sideRect.height * (16.0f / 9)) : .44f;
            auto preview = Panel(root, .06f, .66f - std::clamp(relativeHeight, .20f, .47f), .94f, .66f);
            OpenCameraPreview(preview, *camera);
            if (camera->type != CameraType::FirstPerson) {
                auto hint = Label(root, "", 3, .06f, .01f, .94f, .12f);
                Button(root, "Move camera", .23f, .12f, .77f, .22f, [this, hint] {
                    moving = !moving;
                    if (!moving) {
                        SetMenuCameraGizmo({});
                        if (auto camera = CurrentCamera()) UpdateCameraPreview(*camera);
                        SyncMenuOutput(config, setup);
                        hint->set_text("");
                        return;
                    }
                    hint->set_text("Aim at the camera and hold the trigger.");
                    SetMenuCameraGizmo([this, hint](Pose pose) {
                        if (ChangeCamera([pose](CameraConfig& camera) { SavePose(camera, pose); }))
                            hint->set_text("Camera pose saved.");
                        if (cameraPage == CameraPage::Placement) rebuild = true;
                    });
                });
            }
        }

        void CameraSettings(Transform* parent) {
            auto const camera = CurrentCamera();
            if (!camera) return;
            auto tabs = Panel(parent, .12f, .84f, .88f, .97f);
            Choice(tabs, "Settings", {"Lens", "Placement", "Visibility", "Follow"}, size_t(cameraPage), [this](size_t i) {
                cameraPage = CameraPage(i);
                rebuild = true;
            }, true);
            auto area = Panel(parent, .05f, 0, .95f, .87f);
            auto rows = BSML::Lite::CreateScrollableSettingsContainer(area);
            auto change = [this](auto modify) { ChangeCamera(modify); };
            auto toggle = [&](char const* label, bool current, auto modify) {
                BSML::Lite::CreateToggle(rows, label, current, [change, modify](bool value) {
                    change([=](CameraConfig& c) { modify(c, value); });
                });
            };
            auto number = [&](char const* label, float current, float step, float min, float max, auto modify) {
                BSML::Lite::CreateIncrementSetting(rows, label, step < 1 ? 2 : 0, step, current, min, max,
                    [change, modify](float value) { change([=](CameraConfig& c) { modify(c, value); }); });
            };
            auto choose = [&](char const* label, std::vector<std::string> names, size_t current, auto modify) {
                Choice(rows->get_transform(), label, std::move(names), current, [change, modify](size_t i) {
                    change([=](CameraConfig& c) { modify(c, i); });
                });
            };
            if (cameraPage == CameraPage::Lens) {
                std::vector<std::string> types{"First person", "Positionable"};
                if (camera->type == CameraType::Attached) types.emplace_back("Attached (positionable)");
                Choice(rows->get_transform(), "Camera type", std::move(types),
                       camera->type == CameraType::FirstPerson ? 0 : camera->type == CameraType::Positionable ? 1 : 2,
                       [this](size_t i) {
                    if (i > 1) return;
                    if (ChangeCamera([i](CameraConfig& c) { c.type = i == 0 ? CameraType::FirstPerson : CameraType::Positionable; }))
                        rebuild = true;
                });
                number("Field of view", camera->fov, 1, 1, 179, [](auto& c, auto v) { c.fov = v; });
                toggle("Orthographic", camera->orthographic, [](auto& c, auto v) { c.orthographic = v; });
                number("Near clip (m)", camera->nearZ, .05f, -1, 20, [](auto& c, auto v) { c.nearZ = v; });
                Choice(rows->get_transform(), "Far clip (m)", {"100", "250", "500", "5000", "Imported value"},
                       camera->farZ == 100 ? 0 : camera->farZ == 250 ? 1 : camera->farZ == 500 ? 2 : camera->farZ == 5000 ? 3 : 4,
                       [change](size_t i) {
                    constexpr float distances[]{100, 250, 500, 5000};
                    if (i < std::size(distances)) change([v = distances[i]](auto& c) { c.farZ = v; });
                });
            } else if (cameraPage == CameraPage::Placement) {
                number("Output layer", camera->layer, 1, -1000, 1000, [](auto& c, auto v) { c.layer = int(v); });
                number("Frame X", camera->viewRect.x, .05f, -1, 2, [](auto& c, auto v) { c.viewRect.x = v; });
                number("Frame Y", camera->viewRect.y, .05f, -1, 2, [](auto& c, auto v) { c.viewRect.y = v; });
                number("Frame width", camera->viewRect.width, .05f, .05f, 2, [](auto& c, auto v) { c.viewRect.width = v; });
                number("Frame height", camera->viewRect.height, .05f, .05f, 2, [](auto& c, auto v) { c.viewRect.height = v; });
                char const* positions[]{"Position X (m)", "Position Y (m)", "Position Z (m)"};
                char const* rotations[]{"Rotation X", "Rotation Y", "Rotation Z"};
                for (int i = 0; i < 3; ++i) {
                    number(positions[i], camera->targetPos[i], .1f, -1000, 1000, [i](auto& c, auto v) { c.targetPos[i] = v; });
                    number(rotations[i], camera->targetRot[i], 1, -360, 360, [i](auto& c, auto v) { c.targetRot[i] = v; });
                }
            } else if (cameraPage == CameraPage::Visibility) {
                choose("Walls", {"Visible", "Transparent", "Hidden"}, size_t(camera->visible.walls),
                       [](auto& c, size_t i) { c.visible.walls = WallVisibility(i); });
                choose("Notes", {"Hidden", "Visible", "Custom notes"}, size_t(camera->visible.notes),
                       [](auto& c, size_t i) { c.visible.notes = NoteVisibility(i); });
                choose("Avatar", {"Hidden", "Visible", "Visible in first person"}, size_t(camera->visible.avatar),
                       [](auto& c, size_t i) { c.visible.avatar = AvatarVisibility(i); });
                toggle("Sabers", camera->visible.sabers, [](auto& c, auto v) { c.visible.sabers = v; });
                toggle("Debris", camera->visible.debris, [](auto& c, auto v) { c.visible.debris = v; });
                toggle("Cut particles", camera->visible.cutParticles, [](auto& c, auto v) { c.visible.cutParticles = v; });
                toggle("Game UI", camera->visible.ui, [](auto& c, auto v) { c.visible.ui = v; });
                toggle("Floor", camera->visible.floor, [](auto& c, auto v) { c.visible.floor = v; });
                toggle("Everything else", camera->visible.everythingElse, [](auto& c, auto v) { c.visible.everythingElse = v; });
            } else {
                number("Position smoothing", camera->smoothFollow.position, .5f, 0, 100, [](auto& c, auto v) { c.smoothFollow.position = v; });
                number("Rotation smoothing", camera->smoothFollow.rotation, .5f, 0, 100, [](auto& c, auto v) { c.smoothFollow.rotation = v; });
                toggle("Pivoting offset", camera->smoothFollow.pivotingOffset, [](auto& c, auto v) { c.smoothFollow.pivotingOffset = v; });
                toggle("Follow 360° levels", camera->follow360.enabled, [](auto& c, auto v) { c.follow360.enabled = v; });
                number("360° smoothing", camera->follow360.smoothing, .5f, 0, 100, [](auto& c, auto v) { c.follow360.smoothing = v; });
            }
        }

        void SceneSettings(Transform* parent) {
            auto rows = BSML::Lite::CreateScrollableSettingsContainer(parent);
            std::vector<SceneChoice> options;
            for (auto const& [label, type] : {std::pair{"Menu", SceneType::Menu}, {"Playing", SceneType::Playing},
                                            {"Playing 360°", SceneType::Playing360}, {"Replay", SceneType::Replay}}) {
                auto const it = setup.scenes.scenes.find(type);
                options.push_back({label, kSceneNames[int(type)], false, it == setup.scenes.scenes.end() ?
                                   std::vector<std::string>{} : it->second});
            }
            std::vector<std::string> activeOptions{"Automatic"};
            std::vector<std::string> activeKeys{""};
            for (auto const& [key, cameras] : setup.scenes.customScenes) {
                options.push_back({"Custom · " + key, key, true, cameras});
                if (std::ranges::none_of(cameras, [this](auto const& name) {
                        return std::ranges::find(setup.cameras, name, &CameraConfig::name) != setup.cameras.end();
                    })) continue;
                activeOptions.push_back("Custom · " + key);
                activeKeys.push_back(key);
            }
            size_t const pickedActive = size_t(std::ranges::find(activeKeys, SelectedCustomScene()) - activeKeys.begin());
            Choice(rows->get_transform(), "Active scene", activeOptions, pickedActive < activeKeys.size() ? pickedActive : 0, [this, activeKeys](size_t i) {
                SelectCustomScene(activeKeys[i]);
                SyncMenuOutput(config, setup);
            });

            auto add = BSML::Lite::CreateUIButton(rows, "Add custom scene", [this] {
                OpenDialog("Add custom scene", "", true, "Add", [this](auto const& name) {
                    if (!AddCustomScene(name)) return false;
                    customScene = true;
                    scene = name;
                    Refresh(true);
                    return true;
                });
            });
            add->get_gameObject()->AddComponent<UI::LayoutElement*>()->set_preferredHeight(7);

            std::vector<std::string> labels;
            size_t picked = 0;
            for (size_t i = 0; i < options.size(); ++i) {
                labels.push_back(options[i].label);
                if (options[i].key == scene && options[i].custom == customScene) picked = i;
            }
            Choice(rows->get_transform(), "Assign cameras to", labels, picked, [this, options](size_t i) {
                scene = options[i].key;
                customScene = options[i].custom;
                rebuild = true;
            });
            auto const& assignment = options[picked];
            if (assignment.cameras.empty()) {
                if (assignment.custom) RowText(rows, "Assign a camera to activate this scene.");
                else if (assignment.key == "Menu") RowText(rows, "Empty Menu uses all cameras.");
                else RowText(rows, "Empty scenes use the next automatic match.");
            }
            for (auto const& camera : setup.cameras) {
                bool const assigned = std::ranges::find(assignment.cameras, camera.name) != assignment.cameras.end();
                BSML::Lite::CreateToggle(rows, camera.name, assigned, [this, assignment, name = camera.name](bool value) {
                    bool const saved = SetSceneCamera(assignment.custom, assignment.key, name, value);
                    Report(saved ? "" : "Scene assignment could not be saved.");
                    Refresh(saved);
                });
            }
        }

        void OutputSettings(Transform* parent) {
            auto rows = BSML::Lite::CreateScrollableSettingsContainer(parent);
            BSML::Lite::CreateToggle(rows, "Record songs", config.enabled, [this](bool value) {
                ChangeOutput([=](Config& c) { c.enabled = value; });
            });
            BSML::Lite::CreateToggle(rows, "Record game audio", config.audio, [this](bool value) {
                ChangeOutput([=](Config& c) { c.audio = value; });
            });
            constexpr std::array<std::pair<int, int>, 4> sizes{{{848, 480}, {1280, 720}, {1920, 1080}, {2560, 1440}}};
            std::vector<std::string> resolutions;
            size_t current = sizes.size();
            for (size_t i = 0; i < sizes.size(); ++i) {
                auto const [w, h] = sizes[i];
                if (w == config.width && h == config.height) current = i;
                resolutions.push_back(std::to_string(w) + " × " + std::to_string(h));
            }
            if (current == sizes.size())
                resolutions.push_back(std::to_string(config.width) + " × " + std::to_string(config.height));
            Choice(rows->get_transform(), "Resolution", std::move(resolutions), current, [this, sizes](size_t i) {
                if (i < sizes.size()) ChangeOutput([size = sizes[i]](Config& c) { c.width = size.first; c.height = size.second; }, true);
            });
            constexpr std::array rates{30, 60};
            std::vector<std::string> frameRates;
            for (int rate : rates) frameRates.push_back(std::to_string(rate) + " FPS");
            auto const rate = size_t(std::ranges::find(rates, config.fps) - rates.begin());
            if (rate == rates.size()) frameRates.push_back(std::to_string(config.fps) + " FPS");
            Choice(rows->get_transform(), "Frame rate", std::move(frameRates), rate, [this, rates](size_t i) {
                if (i < rates.size()) ChangeOutput([fps = rates[i]](Config& c) { c.fps = fps; }, true);
            });
            BSML::Lite::CreateIncrementSetting(rows, "Bitrate (Mbps)", 1, .5f, float(config.bitrate) / 1'000'000, 1, 40,
                [this](float value) { ChangeOutput([=](Config& c) { c.bitrate = int(value * 1'000'000); }); });
            Choice(rows->get_transform(), "World preview", {"Hidden", "Menus", "Menus and songs"}, size_t(config.preview), [this](size_t i) {
                ChangeOutput([=](Config& c) { c.preview = PreviewVisibility(i); });
            });
            if (config.width >= 1920 && config.fps >= 60)
                RowText(rows, "High resolution at 60 FPS or more may drop headset frames.");
        }

        void Build() {
            CloseCameraPreview();
            moving = false;
            if (modal) {
                Object::Destroy(modal->get_gameObject());
                modal = nullptr;
            }
            for (auto* panel : {&centerContent, &sideContent}) {
                if (!*panel) continue;
                (*panel)->SetActive(false);
                Object::Destroy(panel->ptr());
            }
            auto root = Panel(center, 0, 0, 1, 1);
            centerContent = root->get_gameObject();
            char const* pages[]{"Cameras", "Scenes", "Output"};
            for (int i = 0; i < 3; ++i) {
                auto button = Button(root, pages[i], .09f + .28f * i, .84f, .35f + .28f * i, .95f, [this, i] {
                    page = Page(i);
                    Report("");
                    rebuild = true;
                });
                button->set_interactable(Page(i) != page);
            }
            statusText = Label(root, status, 3.1f, .07f, .025f, .93f, .10f);
            auto body = Panel(root, 0, .10f, 1, .83f);
            switch (page) {
                case Page::Cameras:
                    CameraPanel();
                    CameraSettings(body);
                    break;
                case Page::Scenes: SceneSettings(body); break;
                case Page::Output: OutputSettings(body); break;
            }
        }
    };

    void Register() {
        BSML::Register::RegisterMainMenuFlowCoordinator("BeatCam", "Third-person camera recording", csTypeOf(SettingsFlow*));
    }
}

namespace BeatCam {
    void SettingsView::LateUpdate() {
        if (!menu || !menu->active || !menu->rebuild) return;
        menu->rebuild = false;
        try {
            menu->Build();
        } catch (std::exception const& error) {
            ERROR("Could not build the BeatCam settings: {}", error.what());
            menu->Report("BeatCam settings could not be displayed.");
        }
    }

    void SettingsView::OnDestroy() {
        CloseCameraPreview();
        if (menu && menu->side) Object::Destroy(menu->side->get_gameObject());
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
            auto side = BSML::Helpers::CreateViewController();
            view->menu = new Settings::Menu{view->get_transform(), side};
            ProvideInitialViewControllers(view, side, nullptr, nullptr, nullptr);
        }
        view->menu->active = true;
        view->menu->Refresh(true);
    }

    void SettingsFlow::DidDeactivate(bool, bool) {
        if (view && view->menu) view->menu->active = false;
        CloseCameraPreview();
    }

    void SettingsFlow::BackButtonWasPressed(HMUI::ViewController*) {
        _parentFlowCoordinator->DismissFlowCoordinator(this, HMUI::ViewController::AnimationDirection::Horizontal, nullptr, false);
    }
}
