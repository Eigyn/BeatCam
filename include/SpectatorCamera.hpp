#pragma once

#include "GlobalNamespace/AudioTimeSyncController.hpp"
#include "UnityEngine/Camera.hpp"
#include "UnityEngine/GameObject.hpp"
#include "UnityEngine/MonoBehaviour.hpp"
#include "UnityEngine/RenderTexture.hpp"
#include "UnityEngine/Pose.hpp"
#include "custom-types/shared/macros.hpp"
#include <functional>
#include <string>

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
    // The settings monitor on parent: every camera of setup, whatever its scene, stacked by layer
    // on config's canvas as recorded, each one's area outlined and named and selected highlighted.
    // No cameras shows the empty canvas.
    void OpenCameraPreview(UnityEngine::Transform* parent, Config const& config, CameraSetup const& setup, std::string const& selected);
    // A camera's settings changed. A camera that only moved keeps its texture.
    void UpdateCameraPreview(CameraConfig const& camera);
    // A camera's area while it is dragged: the monitor shows it there at once, its picture stretched
    // until UpdateCameraPreview gives it a texture of the new size.
    void PreviewCameraArea(CameraConfig const& camera);
    void SelectPreviewCamera(std::string const& name);
    void CloseCameraPreview();
    void StopMenuPreviews();
    // A camera's area moved or its layer changed: the menu output keeps its textures. False when
    // its size changed, so the output needs SyncMenuOutput.
    bool MoveMenuOutputCamera(CameraConfig const& camera);
    // For the selected camera. The callback receives the pose when the trigger is released.
    void SetMenuCameraGizmo(std::function<void(UnityEngine::Pose)> onRelease);

    // The movement script studio's preview: a camera of its own, drawn 16:9 on parent at the
    // monitor's frame rate from whatever pose the studio sets. UI stays out of its view.
    void OpenStudioPreview(UnityEngine::Transform* parent);
    void SetStudioPreviewPose(UnityEngine::Pose pose, float fov);
    void CloseStudioPreview();

    // A recording the player starts and stops, of BeatCam's output in every scene (menus, songs
    // and the loads between), fed by whichever cameras are running. While it runs, songs don't
    // start their own files. Main thread.
    bool StartManualRecording();  // false if it could not start
    void StopManualRecording();
    bool ManualRecordingActive();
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

// Lives as long as the game: keeps the manual recording on whichever listener is active (it
// changes at every scene load), finishes the file when the app is suspended (it may be killed)
// and starts a new one on resume.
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
