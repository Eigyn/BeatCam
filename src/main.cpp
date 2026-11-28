#include "CullingMask.hpp"
#include "GlobalNamespace/AudioTimeSyncController.hpp"
#include "GlobalNamespace/BeatmapCharacteristicSO.hpp"
#include "GlobalNamespace/BeatmapKey.hpp"
#include "GlobalNamespace/GameplayCoreInstaller.hpp"
#include "GlobalNamespace/GameplayCoreSceneSetupData.hpp"
#include "GlobalNamespace/MainFlowCoordinator.hpp"
#include "GlobalNamespace/ParametricBoxFakeGlowController.hpp"
#include "GlobalNamespace/StretchableObstacle.hpp"
#include "Level.hpp"
#include "Settings.hpp"
#include "SpectatorCamera.hpp"
#include "UnityEngine/Color.hpp"
#include "UnityEngine/GameObject.hpp"
#include "UnityEngine/Transform.hpp"
#include "beatsaber-hook/shared/utils/hooking.hpp"
#include "beatsaber-hook/shared/utils/il2cpp-functions.hpp"
#include "custom-types/shared/register.hpp"
#include "logging.hpp"
#include "scotland2/shared/loader.hpp"

#define MOD_EXPORT_FUNC extern "C" __attribute__((visibility("default")))

static modloader::ModInfo modInfo{MOD_ID, VERSION, 0};

// Every level start (including restarts) gets its own spectator and recording.
MAKE_HOOK_MATCH(AudioTimeSyncController_StartSong, &GlobalNamespace::AudioTimeSyncController::StartSong, void,
                GlobalNamespace::AudioTimeSyncController* self, float startTimeOffset) {
    AudioTimeSyncController_StartSong(self, startTimeOffset);
    BeatCam::SpectatorCamera::AttachTo(self);
}

// Runs before StartSong for every level; records what the scene choice needs.
MAKE_HOOK_MATCH(GameplayCoreInstaller_InstallBindings, &GlobalNamespace::GameplayCoreInstaller::InstallBindings, void,
                GlobalNamespace::GameplayCoreInstaller* self) {
    BeatCam::StopMenuPreviews();
    GameplayCoreInstaller_InstallBindings(self);
    BeatCam::Level::is360 = false;
    if (auto data = self->_sceneSetupData)
        if (auto characteristic = data->beatmapKey.beatmapCharacteristic) BeatCam::Level::is360 = characteristic->get_containsRotationEvents();
}

MAKE_HOOK_MATCH(MainFlowCoordinator_DidActivate, &GlobalNamespace::MainFlowCoordinator::DidActivate, void,
                GlobalNamespace::MainFlowCoordinator* self, bool firstActivation, bool addedToHierarchy, bool screenSystemEnabling) {
    MainFlowCoordinator_DidActivate(self, firstActivation, addedToHierarchy, screenSystemEnabling);
    BeatCam::RestoreMenuOutput();
}

// Ported from Camera2 HarmonyPatches/TransparentWalls.cs (MIT): wall glow and core on their own
// layers, so a camera can show walls as frames only or not at all.
MAKE_HOOK_MATCH(StretchableObstacle_SetAllProperties, &GlobalNamespace::StretchableObstacle::SetAllProperties, void,
                GlobalNamespace::StretchableObstacle* self, float width, float height, float length, UnityEngine::Color color,
                float manualUvOffset) {
    StretchableObstacle_SetAllProperties(self, width, height, length, color, manualUvOffset);
    if (!BeatCam::Level::relayerWalls || !self->_obstacleCore) return;
    if (auto glow = self->_obstacleFakeGlow; glow && glow->get_enabled()) glow->get_gameObject()->set_layer(BeatCam::Layer::Walls);
    self->_obstacleCore->get_gameObject()->set_layer(BeatCam::Layer::WallTextures);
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
    BeatCam::Settings::Register();
    INFO("BeatCam loaded, version {}", VERSION);
}
