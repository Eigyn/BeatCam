#pragma once

#include <cstdint>
#include <memory>
#include <vector>

namespace BeatCam {
    class Recording;

    // One camera's texture and where it goes in the video frame, in pixels from the
    // bottom-left (GL and Unity viewport convention). May reach past the frame edges.
    struct FrameLayer {
        uint32_t texture;
        int x, y, width, height;
    };

    // Composites camera textures into a Recording's encoder surface on Unity's render thread.
    // Main thread only; each call queues one GL.IssuePluginEvent, and the render thread runs
    // them in the same order as Unity's own rendering.
    namespace RenderBridge {
        // layers: back to front.
        void QueueFrame(std::shared_ptr<Recording> const& recording, std::vector<FrameLayer> layers, int64_t ptsNs);
        // After the last frame: drops the EGL surface and ends the encoder input.
        void QueueEnd(std::shared_ptr<Recording> const& recording);
    }
}
