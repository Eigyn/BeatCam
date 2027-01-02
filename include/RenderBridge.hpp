#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace Qamera2 {
    class Recording;

    // In pixels from the bottom left; may reach past the frame edges.
    struct FrameLayer {
        uint32_t texture;
        int x, y, width, height;
        bool linear = false;
    };

    // Main thread only, except DrawLayers. The render thread runs the calls in order with Unity's own rendering.
    namespace RenderBridge {
        // layers: back to front.
        void QueueFrame(std::shared_ptr<Recording> const& recording, std::vector<FrameLayer> layers, int64_t ptsNs);
        void QueueEnd(std::shared_ptr<Recording> const& recording);
        void QueueCall(std::function<void()> call);
        // While opaque, everything that samples the texture reads its alpha as 1, whatever was drawn into it.
        void QueueOpaque(uint32_t texture, bool opaque);
        // Render thread only, in a QueueCall. target: a GL texture of Unity's share group.
        bool DrawLayers(uint32_t target, std::vector<FrameLayer> const& layers);
    }
}
