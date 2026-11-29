#pragma once

#include "GlobalNamespace/AudioTimeSyncController.hpp"
#include "UnityEngine/Camera.hpp"
#include "UnityEngine/GameObject.hpp"
#include "UnityEngine/MonoBehaviour.hpp"
#include "UnityEngine/RenderTexture.hpp"
#include "UnityEngine/Pose.hpp"
#include "custom-types/shared/macros.hpp"
#include <functional>

namespace BeatCam {
    struct SpectatorState;
    struct MenuPreviewState;
    struct CameraConfig;
    struct CameraSetup;
    struct Config;

    void SyncMenuOutput(Config const& config, CameraSetup const& setup);
    void RestoreMenuOutput();
    // When a menu scene turns active: after a level the level's camera is briefly still the main
    // one, so the menu cameras start once the menu's own camera takes over.
    void RestoreMenuOutputWhenReady();
    void OpenCameraPreview(UnityEngine::Transform* parent, CameraConfig const& camera);
    void UpdateCameraPreview(CameraConfig const& camera);
    void CloseCameraPreview();
    void StopMenuPreviews();
    // The callback receives the pose when the trigger is released.
    void SetMenuCameraGizmo(std::function<void(UnityEngine::Pose)> onRelease);
}

// Lives on the level's AudioTimeSyncController, so it is destroyed with the level, which
// ends the recording. Owns the spectator cameras and their RenderTextures.
DECLARE_CLASS_CODEGEN(BeatCam, SpectatorCamera, UnityEngine::MonoBehaviour) {
    DECLARE_INSTANCE_FIELD(GlobalNamespace::AudioTimeSyncController*, song);
    DECLARE_INSTANCE_FIELD(UnityEngine::MonoBehaviour*, audioTap);
    DECLARE_INSTANCE_METHOD(void, LateUpdate);
    DECLARE_INSTANCE_METHOD(void, OnDestroy);
    DECLARE_INSTANCE_METHOD(void, OnApplicationPause, bool pauseStatus);

   public:
    static void AttachTo(GlobalNamespace::AudioTimeSyncController* song);

   private:
    void Init();
    void BeginRecording();
    void EndRecording(bool immediate);
    BeatCam::SpectatorState* state = nullptr;
};

// Listener filter on the game's AudioListener: copies the final mix into the recording.
DECLARE_CLASS_CODEGEN(BeatCam, AudioTap, UnityEngine::MonoBehaviour) {
    DECLARE_INSTANCE_METHOD(void, OnAudioFilterRead, ArrayW<float> data, int channels);
};

DECLARE_CLASS_CODEGEN(BeatCam, MenuPreviewRunner, UnityEngine::MonoBehaviour) {
    DECLARE_INSTANCE_METHOD(void, LateUpdate);
    DECLARE_INSTANCE_METHOD(void, OnDestroy);

   public:
    BeatCam::MenuPreviewState* state = nullptr;
};
