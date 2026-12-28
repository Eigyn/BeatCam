#pragma once

#include <map>
#include <optional>
#include <span>
#include <string>

#include "Canvas.hpp"
#include "RenderBridge.hpp"
#include "UnityEngine/GameObject.hpp"
#include "UnityEngine/Quaternion.hpp"
#include "UnityEngine/RectTransform.hpp"
#include "UnityEngine/Texture.hpp"
#include "UnityEngine/Vector3.hpp"

namespace BeatCam {
    struct PreviewLayer {
        UnityEngine::Texture* texture;
        FrameLayer rect;
        // Set: the camera's area gets an outline and this label, drawn over every layer.
        std::string name = {};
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
        // Moves the screen level toward a point, such as the viewer's head.
        void MoveToward(UnityEngine::Vector3 target, float meters);
        // guides: x positions of vertical guide lines, as fractions of the frame's width.
        void SetLayers(std::span<PreviewLayer const> layers, int width, int height, std::span<float const> guides = {});
        // Moves a named layer's picture and outline, stretching the picture to fit, and shows texture in it
        // if there is one. Rebuilds nothing. False if the screen shows no such layer.
        bool MoveLayer(std::string const& name, FrameLayer const& rect, UnityEngine::Texture* texture = nullptr);
        void Highlight(std::string const& name);
        void ShowGrip(std::string const& name, std::optional<CanvasLayout::Grip> grip);
        void ShowNames(bool show);
        UnityEngine::RectTransform* Frame() const { return frame ? frame.ptr() : nullptr; }

       private:
        void ClearImages();
        void PaintOutlines();
        SafePtrUnity<UnityEngine::GameObject> screen;
        SafePtrUnity<UnityEngine::RectTransform> frame;
        std::string highlighted, gripped;
        std::optional<CanvasLayout::Grip> grip;
        bool showNames = true;
        // From SetLayers: the frame's size and each named layer's picture and outline.
        struct Placed {
            SafePtrUnity<UnityEngine::RectTransform> picture, outline;
        };
        std::map<std::string, Placed> named;
        int frameWidth = 1, frameHeight = 1;
    };
}
