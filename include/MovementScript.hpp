#pragma once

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
    // converted (its pause-menu flag has no Camera2 key).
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
    // time passes. The caller owns the pose: onReached(i) means "now exactly at frame i" (also
    // the start point of the next transition); the returned pair is a transition in progress
    // (frame index, eased 0..1 progress from the last reached pose).
    class MovementPlayer {
       public:
        explicit MovementPlayer(MovementScript const* script) : script(script) {}

        // songTime: the song position, used by scripts synced to the song.
        template <typename OnReached>
        std::optional<std::pair<int, float>> Update(float deltaTime, std::optional<float> songTime, OnReached&& onReached) {
            auto const& frames = script->frames;
            if (script->syncToSong && songTime) {
                time = *songTime;
            } else {
                time += deltaTime;
            }
            if (time > script->duration) {
                if (script->duration <= 0) return std::nullopt;
                if (!script->loop) {
                    // Play out to the end once, so a frame that skips past it still lands on the
                    // last keyframe (Camera2 stopped where the previous frame was).
                    if (finished) return std::nullopt;
                    finished = true;
                    time = script->duration;
                } else {
                    time = std::fmod(time, script->duration);
                    lastTime = time;
                    index = 0;
                }
            } else {
                finished = false;
            }
            std::optional<std::pair<int, float>> active;
            for (;;) {
                // Seeking backwards (song restart, replay scrubbing): step back to the current frame.
                if (lastTime > time) {
                    while (index > 0) {
                        index--;
                        if (frames[index].startTime <= time) break;
                    }
                    // The transition into this frame starts from the frame before it, which the
                    // caller's cached pose may be past (Camera2 kept the later pose).
                    if (index > 0) onReached(index - 1);
                    lastTime = time;
                }
                auto const& f = frames[index];
                if (f.startTime > time) break;
                if (f.transitionEndTime <= time) {
                    onReached(index);
                } else {
                    float const progress = (time - f.startTime) / f.duration;
                    active = std::pair{index, f.eased ? EaseInOutCubic01(progress) : progress};
                    break;
                }
                if (++index >= int(frames.size())) {
                    index = 0;
                    break;
                }
            }
            lastTime = time;
            return active;
        }

       private:
        MovementScript const* script;
        float time = 0;
        float lastTime = 0;
        int index = 0;
        bool finished = false;  // a non-looping script has played out
    };
}
