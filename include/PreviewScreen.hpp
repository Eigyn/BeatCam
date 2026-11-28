#pragma once

#include <span>

#include "RenderBridge.hpp"
#include "UnityEngine/GameObject.hpp"
#include "UnityEngine/Quaternion.hpp"
#include "UnityEngine/Texture.hpp"
#include "UnityEngine/Vector3.hpp"

namespace BeatCam {
    struct PreviewLayer {
        UnityEngine::Texture* texture;
        FrameLayer rect;
    };

    // Displays a texture or a back-to-front composition on an HMD-only surface.
    class PreviewScreen {
       public:
        PreviewScreen(UnityEngine::Transform* parent);
        ~PreviewScreen();
        PreviewScreen(PreviewScreen const&) = delete;
        PreviewScreen& operator=(PreviewScreen const&) = delete;

        void PlaceInWorld(UnityEngine::Vector3 position, UnityEngine::Quaternion rotation, float width, float height);
        void FaceViewer(UnityEngine::Vector3 viewer);
        // Moves a screen placed on a canvas off the canvas, toward the viewer.
        void PullForward(float meters);
        void SetTexture(UnityEngine::Texture* texture);
        void SetLayers(std::span<PreviewLayer const> layers, int width, int height);

       private:
        void ClearImages();
        SafePtrUnity<UnityEngine::GameObject> screen;
    };
}
