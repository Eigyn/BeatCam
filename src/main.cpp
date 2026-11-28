#include "GlobalNamespace/AudioTimeSyncController.hpp"
#include "Settings.hpp"
#include "SpectatorCamera.hpp"
#include "UnityEngine/GameObject.hpp"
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
    BeatCam::Settings::Register();
    INFO("BeatCam loaded, version {}", VERSION);
}
