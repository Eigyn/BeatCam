#pragma once

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Plain C++ (no il2cpp): compiled into the mod and into the on-device tests.
namespace BeatCam {
    // Ported from Camera2 Configuration/MovementScript.cs (MIT).
    struct MovementFrame {
        float position[3] = {0, 0, 0};
        float rotation[3] = {0, 0, 0};  // Euler degrees
        float fov = 0;                  // 0: leave the camera's FOV alone
        float duration = 0;             // seconds of transition into this frame
        float holdTime = 0;
        bool eased = false;
        // Set by RetimeMovementScript.
        float startTime = 0, transitionEndTime = 0, endTime = 0;
    };

    struct MovementScript {
        bool syncToSong = false;
        bool activeInPause = false;  // CameraPlus's ActiveInPauseMenu
        bool loop = true;
        std::vector<MovementFrame> frames;
        float duration = 0;
    };

    // Camera2's format, or a CameraPlus script, converted as Camera2 does. nullopt if unreadable or without frames.
    std::optional<MovementScript> ParseMovementScript(std::string const& json);
    // Call after an edit. False if the frames' times add up past a float.
    bool RetimeMovementScript(MovementScript& script);
    // In Camera2's format. A Camera2 original keeps its other keys; a CameraPlus one is converted.
    std::optional<std::string> MovementScriptJson(MovementScript const& script, std::string const* original = nullptr);
    MovementScript DefaultMovementScript();

    // Where playback is at a time: `progress` (eased) of the way between two frames. from == to while
    // holding. The first frame's transition starts from the last frame when the script loops.
    struct ScriptPoint {
        int from, to;
        float progress;
    };
    ScriptPoint ScriptPointAt(MovementScript const& script, float time);

    float EaseInOutCubic01(float value);

    // Ported from Camera2 Middlewares/MovementScriptProcessor.cs (MIT). The caller owns the pose:
    // onReached(i, reset) means "now exactly at frame i" (also the start point of the next transition);
    // the returned pair is a transition in progress (frame index, eased 0..1 progress from the last
    // reached pose). reset restores the camera's base FOV first: at the start and after a backward
    // seek, before keyframes are replayed, and when a looping script reaches its first keyframe, so
    // each pass's FOVs are the ones the studio previews.
    class MovementPlayer {
       public:
        explicit MovementPlayer(MovementScript const* script) : script(script) {}

        template <typename OnReached>
        std::optional<std::pair<int, float>> Update(float deltaTime, std::optional<float> songTime, OnReached&& onReached) {
            auto const& frames = script->frames;
            int const count = int(frames.size());
            float const length = script->duration;
            if (length <= 0) {
                if (!finished)
                    for (int i = 0; i < count; ++i) onReached(i, false);
                finished = true;
                return std::nullopt;
            }
            float next = time + deltaTime;
            bool passEnded = false, back = false;
            if (script->syncToSong && songTime) {
                float const passes = script->loop && *songTime > length ? std::floor(*songTime / length) : 0;
                next = *songTime - passes * length;
                passEnded = passes > pass;
                back = passes < pass;
                pass = passes;
            } else if (script->loop && next > length) {
                next = std::fmod(next, length);
                passEnded = true;
            }
            // A non-looping script stays at its end; a frame that skips past it still lands on the last keyframe.
            next = std::clamp(next, 0.0f, length);
            // Seeking backwards (replay scrubbing) starts the script over.
            bool const restart = !started || back || (!passEnded && next < time);
            started = true;
            if (restart) {
                index = 0;
                onReached(0, true);
            }
            if (script->loop && (restart || passEnded)) {
                // Each pass of a looping script starts where the last one ended, on its last keyframe
                // (as the studio previews it), so the rest of the last pass is reached first.
                for (; index < count; ++index) onReached(index, false);
                index = 0;
            }
            time = next;
            // index stays past the last keyframe until the next pass, so a hold at the end doesn't walk
            // the whole script again every frame.
            std::optional<std::pair<int, float>> active;
            while (index < count) {
                auto const& f = frames[index];
                if (f.startTime > time) break;
                if (f.transitionEndTime > time) {
                    float const progress = (time - f.startTime) / f.duration;
                    active = std::pair{index, f.eased ? EaseInOutCubic01(progress) : progress};
                    break;
                }
                // Only the transition into a loop's first keyframe starts from the last one's FOV.
                onReached(index, script->loop && index == 0);
                ++index;
            }
            return active;
        }

       private:
        MovementScript const* script;
        float time = 0;         // in the current pass
        float pass = 0;         // passes of a song-synced script played before it
        int index = 0;          // the first keyframe not yet reached in this pass
        bool started = false;
        bool finished = false;  // a script with no length has reached its keyframes
    };
}
