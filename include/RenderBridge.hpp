#pragma once

#include <cstdint>
#include <memory>

namespace BeatCam {
    class Recording;

    // Copies a Unity RenderTexture into a Recording's encoder surface on Unity's render
    // thread. Main thread only; each call queues one GL.IssuePluginEvent, and the render
    // thread runs them in the same order as Unity's own rendering.
    namespace RenderBridge {
        void QueueFrame(std::shared_ptr<Recording> const& recording, uint32_t glTexture, int64_t ptsNs);
        // After the last frame: drops the EGL surface and ends the encoder input.
        void QueueEnd(std::shared_ptr<Recording> const& recording);
    }
}
