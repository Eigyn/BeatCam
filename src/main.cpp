#include <exception>
#include <string>

#include "Avatar.hpp"
#include "BeatSaber/BeatAvatarSDK/BeatAvatarVisualController.hpp"
#include "CullingMask.hpp"
#include "GlobalNamespace/AudioTimeSyncController.hpp"
#include "GlobalNamespace/BeatmapCharacteristicSO.hpp"
#include "GlobalNamespace/BeatmapKey.hpp"
#include "GlobalNamespace/FlyingScoreEffect.hpp"
#include "GlobalNamespace/GameplayCoreInstaller.hpp"
#include "GlobalNamespace/GameplayCoreSceneSetupData.hpp"
#include "GlobalNamespace/MainFlowCoordinator.hpp"
#include "GlobalNamespace/ParametricBoxFakeGlowController.hpp"
#include "GlobalNamespace/StretchableObstacle.hpp"
#include "HMUI/ViewController.hpp"
#include "Level.hpp"
#include "Settings.hpp"
#include "SpectatorCamera.hpp"
#include "Studio.hpp"
#include "TMPro/TextMeshPro.hpp"
#include "UnityEngine/Color.hpp"
#include "UnityEngine/GameObject.hpp"
#include "UnityEngine/SceneManagement/Scene.hpp"
#include "UnityEngine/SceneManagement/SceneManager.hpp"
#include "UnityEngine/SpriteRenderer.hpp"
#include "UnityEngine/Transform.hpp"
#include "UnityEngine/Vector3.hpp"
#include "beatsaber-hook/shared/utils/hooking.hpp"
#include "beatsaber-hook/shared/utils/il2cpp-functions.hpp"
#include "custom-types/shared/register.hpp"
#include "logging.hpp"
#include "scotland2/shared/loader.hpp"

#define MOD_EXPORT_FUNC extern "C" __attribute__((visibility("default")))

static modloader::ModInfo modInfo{MOD_ID, VERSION, 0};

// The game's and other mods' exceptions must reach Unity through these hooks as they would
// without BeatCam, so no hook catches around the original call (a catching hook aborts the
// game instead). Only BeatCam's own part is guarded, and its errors are logged.
template <typename F>
static void Guarded(char const* where, F&& f) {
    try {
        f();
    } catch (std::exception const& e) {
        ERROR("{}: {}", where, e.what());
    } catch (...) {
        ERROR("{}: unknown error", where);
    }
}

// Every level start (including restarts) gets its own spectator and recording.
MAKE_HOOK_MATCH_NO_CATCH(AudioTimeSyncController_StartSong, &GlobalNamespace::AudioTimeSyncController::StartSong, void,
                         GlobalNamespace::AudioTimeSyncController* self, float startTimeOffset) {
    AudioTimeSyncController_StartSong(self, startTimeOffset);
    // The studio's level only provides the environment: no recording, no song cameras.
    Guarded("Starting the spectator", [&] { if (!BeatCam::Studio::Active()) BeatCam::SpectatorCamera::AttachTo(self); });
}

// Runs before StartSong for every level; records what the scene choice needs.
MAKE_HOOK_MATCH_NO_CATCH(GameplayCoreInstaller_InstallBindings, &GlobalNamespace::GameplayCoreInstaller::InstallBindings, void,
                         GlobalNamespace::GameplayCoreInstaller* self) {
    Guarded("Closing the menu cameras", [] { BeatCam::StopMenuPreviews(); });
    GameplayCoreInstaller_InstallBindings(self);
    Guarded("Reading the level", [&] {
        BeatCam::Level::is360 = false;
        if (auto data = self->_sceneSetupData)
            if (auto characteristic = data->beatmapKey.beatmapCharacteristic) BeatCam::Level::is360 = characteristic->get_containsRotationEvents();
    });
}

MAKE_HOOK_MATCH_NO_CATCH(MainFlowCoordinator_DidActivate, &GlobalNamespace::MainFlowCoordinator::DidActivate, void,
                         GlobalNamespace::MainFlowCoordinator* self, bool firstActivation, bool addedToHierarchy, bool screenSystemEnabling) {
    MainFlowCoordinator_DidActivate(self, firstActivation, addedToHierarchy, screenSystemEnabling);
    Guarded("Starting the avatar", [] { BeatCam::Avatar::Start(); });
    Guarded("Starting the menu cameras", [] { BeatCam::RestoreMenuOutput(); });
}

// After a level the game returns to the results screen without reactivating MainFlowCoordinator,
// so the menu cameras also start when a menu scene becomes active, as Camera2 Utils/GameScenes.cs
// (MIT) watches for.
MAKE_HOOK_MATCH_NO_CATCH(SceneManager_Internal_ActiveSceneChanged, &UnityEngine::SceneManagement::SceneManager::Internal_ActiveSceneChanged, void,
                         UnityEngine::SceneManagement::Scene previous, UnityEngine::SceneManagement::Scene next) {
    SceneManager_Internal_ActiveSceneChanged(previous, next);
    Guarded("Watching for the menu", [&] {
        if (!next.IsValid()) return;
        auto const name = static_cast<std::string>(next.get_name());
        if (name != "MainMenu" && name != "MenuCore" && name != "MenuViewCore" && name != "MenuViewControllers") return;
        INFO("Menu scene {} is active", name);
        BeatCam::RestoreMenuOutputWhenReady();
    });
}

MAKE_HOOK_MATCH_NO_CATCH(BeatAvatarVisualController_Awake, &BeatSaber::BeatAvatarSDK::BeatAvatarVisualController::Awake, void,
                         BeatSaber::BeatAvatarSDK::BeatAvatarVisualController* self) {
    BeatAvatarVisualController_Awake(self);
    Guarded("Noticing an avatar", [&] { BeatCam::Avatar::Woke(self); });
}

// Every screen the game shows, including other mods' BSML screens, gets its default-layer
// canvases moved to the UI layer, so cameras with UI hidden hide them too.
MAKE_HOOK_MATCH_NO_CATCH(ViewController_Activate, &HMUI::ViewController::__Activate, void, HMUI::ViewController* self,
                         bool addedToHierarchy, bool screenSystemEnabling) {
    ViewController_Activate(self, addedToHierarchy, screenSystemEnabling);
    Guarded("Moving a screen to the UI layer", [&] { BeatCam::Settings::MoveCanvasesToUI(self); });
}

// Ported from Camera2 HarmonyPatches/TransparentWalls.cs (MIT): wall glow and core on their own
// layers, so a camera can show walls as frames only or not at all.
MAKE_HOOK_MATCH_NO_CATCH(StretchableObstacle_SetAllProperties, &GlobalNamespace::StretchableObstacle::SetAllProperties, void,
                         GlobalNamespace::StretchableObstacle* self, float width, float height, float length, UnityEngine::Color color,
                         float manualUvOffset) {
    StretchableObstacle_SetAllProperties(self, width, height, length, color, manualUvOffset);
    Guarded("Moving a wall's layers", [&] {
        if (!BeatCam::Level::relayerWalls || !self->_obstacleCore) return;
        if (auto glow = self->_obstacleFakeGlow; glow && glow->get_enabled()) glow->get_gameObject()->set_layer(BeatCam::Layer::Walls);
        self->_obstacleCore->get_gameObject()->set_layer(BeatCam::Layer::WallTextures);
    });
}

// The flying score's text is on the UI layer but the rest of the effect (the outline shown for a
// centered cut) is not, so cameras with UI hidden still showed it. Keep the whole effect on the text's layer.
MAKE_HOOK_MATCH_NO_CATCH(FlyingScoreEffect_InitAndPresent, &GlobalNamespace::FlyingScoreEffect::InitAndPresent, void,
                         GlobalNamespace::FlyingScoreEffect* self, GlobalNamespace::IReadonlyCutScoreBuffer* cutScoreBuffer, float duration,
                         UnityEngine::Vector3 targetPos, UnityEngine::Color color) {
    FlyingScoreEffect_InitAndPresent(self, cutScoreBuffer, duration, targetPos, color);
    Guarded("Moving the flying score's layer", [&] {
        if (!self->_text) return;
        int const layer = self->_text->get_gameObject()->get_layer();
        // The game reuses its effects, which keep their layers, so each one is moved only once.
        if (auto outline = self->_maxCutDistanceScoreIndicator; outline && outline->get_gameObject()->get_layer() == layer) return;
        for (auto part : self->GetComponentsInChildren<UnityEngine::Transform*>(true)) part->get_gameObject()->set_layer(layer);
    });
}

// Called very early by scotland2, before il2cpp is usable.
MOD_EXPORT_FUNC void setup(CModInfo* info) noexcept {
    *info = modInfo.to_c();
    Paper::Logger::RegisterFileContextId(MOD_ID);
}

// Called on the main thread once il2cpp and our dependencies are loaded.
MOD_EXPORT_FUNC void late_load() noexcept {
    il2cpp_functions::Init();
    custom_types::Register::AutoRegister();
    // beatsaber-hook 6 (1.40.8) takes the logger by non-const reference.
    static auto hookLogger = Paper::ConstLoggerContext(MOD_ID);
    INSTALL_HOOK(hookLogger, AudioTimeSyncController_StartSong);
    INSTALL_HOOK(hookLogger, GameplayCoreInstaller_InstallBindings);
    INSTALL_HOOK(hookLogger, MainFlowCoordinator_DidActivate);
    INSTALL_HOOK(hookLogger, StretchableObstacle_SetAllProperties);
    INSTALL_HOOK(hookLogger, FlyingScoreEffect_InitAndPresent);
    INSTALL_HOOK(hookLogger, SceneManager_Internal_ActiveSceneChanged);
    INSTALL_HOOK(hookLogger, ViewController_Activate);
    INSTALL_HOOK(hookLogger, BeatAvatarVisualController_Awake);
    BeatCam::Settings::Register();
    INFO("BeatCam loaded, version {}", VERSION);
}
