#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace BeatCam {
    class Recording;

    // One camera's texture and where it goes in the video frame, in pixels from the
    // bottom-left (GL and Unity viewport convention). May reach past the frame edges.
    struct FrameLayer {
        uint32_t texture;
        int x, y, width, height;
        // Sampling gives linear values. True for every texture in a linear-color-space game.
        bool linear = false;
    };

    // Composites camera textures into a Recording's encoder surface on Unity's render thread.
    // Main thread only; each call queues one GL.IssuePluginEvent, and the render thread runs
    // them in the same order as Unity's own rendering.
    namespace RenderBridge {
        // layers: back to front.
        void QueueFrame(std::shared_ptr<Recording> const& recording, std::vector<FrameLayer> layers, int64_t ptsNs);
        // After the last frame: drops the EGL surface and ends the encoder input.
        void QueueEnd(std::shared_ptr<Recording> const& recording);
        // Runs call on the render thread, in order with Unity's rendering and the calls above.
        void QueueCall(std::function<void()> call);
        // Render thread only, once a queued command has run: composites layers (back to front)
        // into a GL texture of Unity's share group. False if it could not.
        bool DrawLayers(uint32_t target, int width, int height, std::vector<FrameLayer> const& layers);
    }
}
