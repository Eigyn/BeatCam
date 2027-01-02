#pragma once

#include "GlobalNamespace/AudioTimeSyncController.hpp"
#include "UnityEngine/Camera.hpp"
#include "UnityEngine/GameObject.hpp"
#include "UnityEngine/MonoBehaviour.hpp"
#include "UnityEngine/RenderTexture.hpp"
#include "UnityEngine/Pose.hpp"
#include "UnityEngine/RectTransform.hpp"
#include "custom-types/shared/macros.hpp"
#include <functional>
#include <optional>
#include <string>

#include "Canvas.hpp"

namespace Qamera2 {
    struct SpectatorState;
    struct MenuPreviewState;
    struct CameraConfig;
    struct CameraSetup;
    struct Config;

    // Main thread only, like everything here except AudioTap.
    void SyncMenuOutput(Config const& config, CameraSetup const& setup);
    void RestoreMenuOutput();
    // After a level its camera is briefly still the main one, so this waits for the menu's own.
    void RestoreMenuOutputWhenReady();

    void OpenCameraPreview(UnityEngine::Transform* parent, Config const& config, CameraSetup const& setup, std::string const& selected);
    void UpdateCameraPreview(CameraConfig const& camera);
    void PreviewCameraArea(CameraConfig const& camera);
    void SelectPreviewCamera(std::string const& name);
    void ShowPreviewGrip(std::string const& name, std::optional<CanvasLayout::Grip> grip);
    void ShowPreviewNames(bool show);
    // Look it up every frame: updates replace it, and it is null while the monitor is closed.
    UnityEngine::RectTransform* CameraPreviewFrame();
    void CloseCameraPreview();
    void StopMenuPreviews();
    // False when the area's size changed, so the output needs SyncMenuOutput.
    bool MoveMenuOutputCamera(CameraConfig const& camera);
    void SetMenuCameraGizmo(std::function<void(UnityEngine::Pose)> onRelease);
    bool MenuCameraGizmoAimed();

    void OpenStudioPreview(UnityEngine::Transform* parent);
    void SetStudioPreviewPose(UnityEngine::Pose pose, float fov);
    void CloseStudioPreview();

    bool StartManualRecording();
    void StopManualRecording();
    bool ManualRecordingActive();
}

DECLARE_CLASS_CODEGEN(Qamera2, SpectatorCamera, UnityEngine::MonoBehaviour) {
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
    Qamera2::SpectatorState* state = nullptr;
};

// On the game's AudioListener, on the audio thread.
DECLARE_CLASS_CODEGEN(Qamera2, AudioTap, UnityEngine::MonoBehaviour) {
    DECLARE_INSTANCE_METHOD(void, OnAudioFilterRead, ArrayW<float> data, int channels);
};

DECLARE_CLASS_CODEGEN(Qamera2, ManualRecorder, UnityEngine::MonoBehaviour) {
    DECLARE_INSTANCE_METHOD(void, Update);
    DECLARE_INSTANCE_METHOD(void, OnApplicationPause, bool pauseStatus);

   public:
    bool resumeRecording = false;
};

DECLARE_CLASS_CODEGEN(Qamera2, MenuPreviewRunner, UnityEngine::MonoBehaviour) {
    DECLARE_INSTANCE_METHOD(void, LateUpdate);
    DECLARE_INSTANCE_METHOD(void, OnDestroy);

   public:
    Qamera2::MenuPreviewState* state = nullptr;
};
