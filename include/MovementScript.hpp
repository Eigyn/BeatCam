#pragma once

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Plain C++ (no il2cpp), so the tests build it too.
namespace Qamera2 {
    // Ported from Camera2 Configuration/MovementScript.cs (MIT).
    struct MovementFrame {
        float position[3] = {0, 0, 0};
        float rotation[3] = {0, 0, 0};
        float fov = 0;  // 0: leave the camera's FOV alone
        float duration = 0;
        float holdTime = 0;
        bool eased = false;
        float startTime = 0, transitionEndTime = 0, endTime = 0;
    };

    struct MovementScript {
        bool syncToSong = false;
        bool activeInPause = false;
        bool loop = true;
        std::vector<MovementFrame> frames;
        float duration = 0;
    };

    std::optional<MovementScript> ParseMovementScript(std::string const& json);
    // Call after an edit. False if the frames' times add up past a float.
    bool RetimeMovementScript(MovementScript& script);
    std::optional<std::string> MovementScriptJson(MovementScript const& script, std::string const* original = nullptr);
    MovementScript DefaultMovementScript();

    struct ScriptPoint {
        int from, to;
        float progress;
    };
    ScriptPoint ScriptPointAt(MovementScript const& script, float time);

    float EaseInOutCubic01(float value);

    // Ported from Camera2 Middlewares/MovementScriptProcessor.cs (MIT). onReached(i, reset): exactly at keyframe i
    // now, where the next transition starts; reset: back to the camera's base FOV first.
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
            next = std::clamp(next, 0.0f, length);
            bool const restart = !started || back || (!passEnded && next < time);
            started = true;
            if (restart) {
                index = 0;
                onReached(0, true);
            }
            if (script->loop && (restart || passEnded)) {
                for (; index < count; ++index) onReached(index, false);
                index = 0;
            }
            time = next;
            std::optional<std::pair<int, float>> active;
            while (index < count) {
                auto const& f = frames[index];
                if (f.startTime > time) break;
                if (f.transitionEndTime > time) {
                    float const progress = (time - f.startTime) / f.duration;
                    active = std::pair{index, f.eased ? EaseInOutCubic01(progress) : progress};
                    break;
                }
                onReached(index, script->loop && index == 0);
                ++index;
            }
            return active;
        }

       private:
        MovementScript const* script;
        float time = 0;
        float pass = 0;
        int index = 0;
        bool started = false;
        bool finished = false;
    };
}
