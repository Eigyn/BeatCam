#include "MovementScript.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>

#include "beatsaber-hook/shared/rapidjson/include/rapidjson/document.h"

namespace BeatCam {
    namespace {
        using Value = rapidjson::Value;

        float Num(Value const& obj, char const* key, float fallback = 0) {
            auto it = obj.FindMember(key);
            if (it == obj.MemberEnd()) return fallback;
            if (it->value.IsNumber()) return it->value.GetFloat();
            // CameraPlus scripts often store numbers and bools as strings.
            if (it->value.IsString()) return std::strtof(it->value.GetString(), nullptr);
            return fallback;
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
            s.syncToSong = !Flag(doc, "activeinpausemenu", false);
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
        rapidjson::Document doc;
        if (json.find("Movements") != std::string::npos) {
            std::string lower = json;
            std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return std::tolower(c); });
            doc.Parse(lower.c_str());
            if (doc.HasParseError() || !doc.IsObject()) return std::nullopt;
            ParseCameraPlus(doc, s);
        } else {
            doc.Parse(json.c_str());
            if (doc.HasParseError() || !doc.IsObject()) return std::nullopt;
            ParseCamera2(doc, s);
        }
        if (s.frames.empty()) return std::nullopt;

        float time = 0;
        for (auto& f : s.frames) {
            f.startTime = time;
            time = f.transitionEndTime = time + f.duration;
            time = f.endTime = time + f.holdTime;
        }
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
