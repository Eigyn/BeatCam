#pragma once

#include "UnityEngine/Camera.hpp"
#include "UnityEngine/GameObject.hpp"
#include "UnityEngine/MonoBehaviour.hpp"
#include "UnityEngine/RenderTexture.hpp"
#include "custom-types/shared/macros.hpp"

namespace BeatCam {
    struct SpectatorState;
}

// Lives on the level's AudioTimeSyncController, so it is destroyed with the level, which
// ends the recording. Owns the cloned spectator camera and its RenderTexture.
DECLARE_CLASS_CODEGEN(BeatCam, SpectatorCamera, UnityEngine::MonoBehaviour) {
    DECLARE_INSTANCE_FIELD(UnityEngine::Camera*, spectator);
    DECLARE_INSTANCE_FIELD(UnityEngine::RenderTexture*, target);
    DECLARE_INSTANCE_FIELD(UnityEngine::MonoBehaviour*, audioTap);
    DECLARE_INSTANCE_METHOD(void, LateUpdate);
    DECLARE_INSTANCE_METHOD(void, OnDestroy);

   public:
    static void AttachTo(UnityEngine::GameObject* host);

   private:
    void Init();
    BeatCam::SpectatorState* state = nullptr;
};

// Listener filter on the game's AudioListener: copies the final mix into the recording.
DECLARE_CLASS_CODEGEN(BeatCam, AudioTap, UnityEngine::MonoBehaviour) {
    DECLARE_INSTANCE_METHOD(void, OnAudioFilterRead, ArrayW<float> data, int channels);
};
