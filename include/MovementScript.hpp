#pragma once

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Plain C++ (no il2cpp): compiled into the mod and into the on-device tests.
namespace BeatCam {
    // Ported from Camera2 Configuration/MovementScript.cs (MIT): a list of keyframes.
    struct MovementFrame {
        float position[3] = {0, 0, 0};
        float rotation[3] = {0, 0, 0};  // Euler degrees
        float fov = 0;                  // 0: leave the camera's FOV alone
        float duration = 0;             // transition time into this frame
        float holdTime = 0;
        bool eased = false;
        // Filled in by ParseMovementScript.
        float startTime = 0, transitionEndTime = 0, endTime = 0;
    };

    struct MovementScript {
        bool syncToSong = false;
        // CameraPlus's ActiveInPauseMenu: keeps moving while the game is paused.
        bool activeInPause = false;
        bool loop = true;
        std::vector<MovementFrame> frames;
        float duration = 0;
    };

    // Camera2's format, or a CameraPlus script (detected by its "Movements" key), which is
    // converted the way Camera2 converts it. nullopt if unreadable or without frames.
    std::optional<MovementScript> ParseMovementScript(std::string const& json);
    // Fills in the frames' times and the duration after an edit. False if they don't add up to a finite time.
    bool RetimeMovementScript(MovementScript& script);
    // The script in Camera2's format. A Camera2 original keeps its other keys; a CameraPlus one is
    // converted, its pause-menu flag kept in a key of BeatCam's own that Camera2 ignores.
    std::optional<std::string> MovementScriptJson(MovementScript const& script, std::string const* original = nullptr);
    // A new script: a five-second pan behind the player between two keyframes.
    MovementScript DefaultMovementScript();

    // Where a script is at a time (clamped to its length), as playback places it: moving from frame
    // `from` to frame `to`, `progress` (eased) of the way. from == to while holding. The first frame's
    // transition starts from the last frame when the script loops.
    struct ScriptPoint {
        int from, to;
        float progress;
    };
    ScriptPoint ScriptPointAt(MovementScript const& script, float time);

    float EaseInOutCubic01(float value);

    // Ported from Camera2 Middlewares/MovementScriptProcessor.cs (MIT): walks the keyframes as
    // time passes. The caller owns the pose: onReached(i, reset) means "now exactly at frame i" (also
    // the start point of the next transition); the returned pair is a transition in progress
    // (frame index, eased 0..1 progress from the last reached pose). reset restores the camera's
    // base FOV first: at the start and after a backward seek, before keyframes are replayed, and when
    // a looping script reaches its first keyframe, so each pass's FOVs are the ones the studio previews.
    class MovementPlayer {
       public:
        explicit MovementPlayer(MovementScript const* script) : script(script) {}

        // songTime: the song position, used by scripts synced to the song.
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
            // Where the script is in its current pass now, and whether the last pass ended on the way.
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
            // Seeking backwards (replay scrubbing) steps back to the start, as the script did at first.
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
            // From the first keyframe not yet reached. Past the last, it stays there until the next
            // pass, so a hold at the end doesn't walk the whole script again every frame.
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
