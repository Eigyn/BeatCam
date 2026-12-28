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

namespace BeatCam {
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

    // The settings monitor: every camera of setup, whatever its scene, stacked by layer.
    void OpenCameraPreview(UnityEngine::Transform* parent, Config const& config, CameraSetup const& setup, std::string const& selected);
    void UpdateCameraPreview(CameraConfig const& camera);
    // While an area is dragged: only moves the picture, stretched until UpdateCameraPreview.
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
    // For the selected camera. onRelease gets the pose when the trigger is released.
    void SetMenuCameraGizmo(std::function<void(UnityEngine::Pose)> onRelease);
    bool MenuCameraGizmoAimed();

    void OpenStudioPreview(UnityEngine::Transform* parent);
    void SetStudioPreviewPose(UnityEngine::Pose pose, float fov);
    void CloseStudioPreview();

    // The player's own recording, through menus, songs and loads. While it runs, songs start no files.
    bool StartManualRecording();  // false if it could not start
    void StopManualRecording();
    bool ManualRecordingActive();
}

// Lives on the level's AudioTimeSyncController, so the level's end destroys it and ends its recording.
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

// On the game's AudioListener: copies the final mix into the recording, on the audio thread.
DECLARE_CLASS_CODEGEN(BeatCam, AudioTap, UnityEngine::MonoBehaviour) {
    DECLARE_INSTANCE_METHOD(void, OnAudioFilterRead, ArrayW<float> data, int channels);
};

// Lives as long as the game. Finishes the manual recording when the app is suspended, as it may be
// killed then, and starts a new one on resume.
DECLARE_CLASS_CODEGEN(BeatCam, ManualRecorder, UnityEngine::MonoBehaviour) {
    DECLARE_INSTANCE_METHOD(void, Update);
    DECLARE_INSTANCE_METHOD(void, OnApplicationPause, bool pauseStatus);

   public:
    bool resumeRecording = false;
};

DECLARE_CLASS_CODEGEN(BeatCam, MenuPreviewRunner, UnityEngine::MonoBehaviour) {
    DECLARE_INSTANCE_METHOD(void, LateUpdate);
    DECLARE_INSTANCE_METHOD(void, OnDestroy);

   public:
    BeatCam::MenuPreviewState* state = nullptr;
};
