#include "MovementScript.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>

#include "JsonFile.hpp"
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

        // BeatCam's own key in Camera2's format: CameraPlus's ActiveInPauseMenu, kept when such a script is saved.
        constexpr char const* kActiveInPause = "activeInPauseMenu";

        void ParseCamera2(Value const& doc, MovementScript& s) {
            s.syncToSong = Flag(doc, "syncToSong", false);
            s.loop = Flag(doc, "loop", true);
            s.activeInPause = Flag(doc, kActiveInPause, false);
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
        if (s.frames.empty() || !RetimeMovementScript(s)) return std::nullopt;
        return s;
    }

    bool RetimeMovementScript(MovementScript& s) {
        float time = 0;
        for (auto& f : s.frames) {
            f.startTime = time;
            time = f.transitionEndTime = time + f.duration;
            time = f.endTime = time + f.holdTime;
        }
        s.duration = time;
        return std::isfinite(time);  // finite times can still add up past a float
    }

    std::optional<std::string> MovementScriptJson(MovementScript const& s, std::string const* original) {
        rapidjson::Document doc;
        if (original) doc.Parse(original->c_str());
        bool const cameraPlus = !doc.HasParseError() && doc.IsObject() && std::any_of(doc.MemberBegin(), doc.MemberEnd(), [](auto const& m) {
            std::string name(m.name.GetString(), m.name.GetStringLength());
            std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return std::tolower(c); });
            return name == "movements";
        });
        if (!original || doc.HasParseError() || !doc.IsObject() || cameraPlus) doc.SetObject();
        auto& a = doc.GetAllocator();
        // Four decimals: floats written as doubles would otherwise carry their binary noise into the file.
        auto number = [](float v) { return rapidjson::Value(std::round(double(v) * 1e4) / 1e4); };
        auto vec = [&](float const (&v)[3]) {
            rapidjson::Value out(rapidjson::kObjectType);
            out.AddMember("x", number(v[0]), a);
            out.AddMember("y", number(v[1]), a);
            out.AddMember("z", number(v[2]), a);
            return out;
        };
        rapidjson::Value frames(rapidjson::kArrayType);
        for (auto const& f : s.frames) {
            rapidjson::Value frame(rapidjson::kObjectType);
            frame.AddMember("position", vec(f.position), a);
            frame.AddMember("rotation", vec(f.rotation), a);
            frame.AddMember("FOV", number(f.fov), a);
            frame.AddMember("duration", number(f.duration), a);
            frame.AddMember("holdTime", number(f.holdTime), a);
            frame.AddMember("transition", rapidjson::StringRef(f.eased ? "Eased" : "Linear"), a);
            frames.PushBack(frame, a);
        }
        JsonFile::Set(doc, "syncToSong", rapidjson::Value(s.syncToSong), a);
        JsonFile::Set(doc, "loop", rapidjson::Value(s.loop), a);
        if (s.activeInPause) JsonFile::Set(doc, kActiveInPause, rapidjson::Value(true), a);
        else doc.RemoveMember(kActiveInPause);
        JsonFile::Set(doc, "frames", std::move(frames), a);
        return JsonFile::Serialize(doc);
    }

    MovementScript DefaultMovementScript() {
        MovementScript s;
        // Behind the player on each side, 1.8 m up, looking past them at a point 2 m down the track.
        MovementFrame left{{-1.5f, 1.8f, -2.5f}, {4.8f, 18.4f, 0}};
        MovementFrame right{{1.5f, 1.8f, -2.5f}, {4.8f, 341.6f, 0}};
        right.duration = 5;
        right.eased = true;
        s.frames = {left, right};
        RetimeMovementScript(s);
        return s;
    }

    ScriptPoint ScriptPointAt(MovementScript const& s, float time) {
        int const n = int(s.frames.size());
        if (n == 0) return {0, 0, 0};
        time = std::clamp(time, 0.0f, std::max(s.duration, 0.0f));
        for (int i = 0; i < n; ++i) {
            auto const& f = s.frames[i];
            if (f.duration > 0 && time < f.transitionEndTime) {
                float const progress = std::clamp((time - f.startTime) / f.duration, 0.0f, 1.0f);
                return {i > 0 ? i - 1 : s.loop ? n - 1 : 0, i, f.eased ? EaseInOutCubic01(progress) : progress};
            }
            if (time < f.endTime) return {i, i, 1};
        }
        return {n - 1, n - 1, 1};
    }

    float EaseInOutCubic01(float value) {
        value /= 0.5f;
        if (value < 1) return 0.5f * value * value * value;
        value -= 2;
        return 0.5f * (value * value * value + 2);
    }
}
