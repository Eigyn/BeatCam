#include "MovementScript.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>

#include "beatsaber-hook/shared/rapidjson/include/rapidjson/document.h"

namespace BeatCam {
    namespace {
        using Value = rapidjson::Value;

        // NaN and infinity (strings like "NaN", or numbers too big for a float) read as missing,
        // so they never reach a camera's transform.
        float Num(Value const& obj, char const* key, float fallback = 0) {
            auto it = obj.FindMember(key);
            if (it == obj.MemberEnd()) return fallback;
            float value = fallback;
            if (it->value.IsNumber()) value = it->value.GetFloat();
            // CameraPlus scripts often store numbers and bools as strings.
            else if (it->value.IsString()) value = std::strtof(it->value.GetString(), nullptr);
            return std::isfinite(value) ? value : fallback;
        }

        bool Flag(Value const& obj, char const* key, bool fallback) {
            auto it = obj.FindMember(key);
            if (it == obj.MemberEnd()) return fallback;
            if (it->value.IsBool()) return it->value.GetBool();
            if (it->value.IsString()) return std::string_view(it->value.GetString()) == "true";
            return fallback;
        }

        void Vec(Value const& obj, char const* key, float (&out)[3]) {
            auto it = obj.FindMember(key);
            if (it == obj.MemberEnd() || !it->value.IsObject()) return;
            out[0] = Num(it->value, "x");
            out[1] = Num(it->value, "y");
            out[2] = Num(it->value, "z");
        }

        void ParseCamera2(Value const& doc, MovementScript& s) {
            s.syncToSong = Flag(doc, "syncToSong", false);
            s.loop = Flag(doc, "loop", true);
            auto frames = doc.FindMember("frames");
            if (frames == doc.MemberEnd() || !frames->value.IsArray()) return;
            for (auto& f : frames->value.GetArray()) {
                if (!f.IsObject()) continue;
                MovementFrame m;
                Vec(f, "position", m.position);
                Vec(f, "rotation", m.rotation);
                m.fov = Num(f, "FOV");
                m.duration = Num(f, "duration");
                m.holdTime = Num(f, "holdTime");
                auto t = f.FindMember("transition");
                m.eased = t != f.MemberEnd() && ((t->value.IsString() && std::string_view(t->value.GetString()) == "Eased") ||
                                                 (t->value.IsInt() && t->value.GetInt() == 1));
                s.frames.push_back(m);
            }
        }

        // Keys are lowercase here: Camera2 lowercases the whole CameraPlus file before reading it.
        void ParseCameraPlus(Value const& doc, MovementScript& s) {
            s.activeInPause = Flag(doc, "activeinpausemenu", false);
            s.syncToSong = !s.activeInPause;
            auto moves = doc.FindMember("movements");
            if (moves == doc.MemberEnd() || !moves->value.IsArray()) return;
            for (auto& mv : moves->value.GetArray()) {
                if (!mv.IsObject()) continue;
                MovementFrame from, to;
                Vec(mv, "startpos", from.position);
                Vec(mv, "startrot", from.rotation);
                if (auto p = mv.FindMember("startpos"); p != mv.MemberEnd() && p->value.IsObject()) from.fov = Num(p->value, "fov");
                Vec(mv, "endpos", to.position);
                Vec(mv, "endrot", to.rotation);
                if (auto p = mv.FindMember("endpos"); p != mv.MemberEnd() && p->value.IsObject()) to.fov = Num(p->value, "fov");
                to.duration = Num(mv, "duration");
                to.holdTime = Num(mv, "delay");
                to.eased = Flag(mv, "easetransition", false);
                s.frames.push_back(from);
                s.frames.push_back(to);
            }
        }
    }

    std::optional<MovementScript> ParseMovementScript(std::string const& json) {
        MovementScript s;
        auto lower = [](std::string text) {
            std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return std::tolower(c); });
            return text;
        };
        rapidjson::Document doc;
        doc.Parse(json.c_str());
        if (doc.HasParseError() || !doc.IsObject()) return std::nullopt;
        // A CameraPlus script has a top-level "Movements" list. The word elsewhere, such as in a
        // Camera2 script's note, doesn't make it one.
        bool const cameraPlus = std::any_of(doc.MemberBegin(), doc.MemberEnd(), [&](auto const& member) {
            return lower(std::string(member.name.GetString(), member.name.GetStringLength())) == "movements";
        });
        if (cameraPlus) {
            doc.Parse(lower(json).c_str());
            if (doc.HasParseError() || !doc.IsObject()) return std::nullopt;
            ParseCameraPlus(doc, s);
        } else {
            ParseCamera2(doc, s);
        }
        if (s.frames.empty()) return std::nullopt;

        float time = 0;
        for (auto& f : s.frames) {
            f.startTime = time;
            time = f.transitionEndTime = time + f.duration;
            time = f.endTime = time + f.holdTime;
        }
        if (!std::isfinite(time)) return std::nullopt;  // finite times can still add up past a float
        s.duration = time;
        return s;
    }

    float EaseInOutCubic01(float value) {
        value /= 0.5f;
        if (value < 1) return 0.5f * value * value * value;
        value -= 2;
        return 0.5f * (value * value * value + 2);
    }
}
