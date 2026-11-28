#include "CameraConfig.hpp"

#include <cstdlib>
#include <strings.h>

#include "beatsaber-hook/shared/rapidjson/include/rapidjson/document.h"

namespace BeatCam {
    namespace {
        using Value = rapidjson::Value;

        Value const* Member(Value const& obj, char const* key) {
            auto it = obj.FindMember(key);
            return it == obj.MemberEnd() ? nullptr : &it->value;
        }

        void ReadBool(Value const& obj, char const* key, bool& out) {
            if (auto v = Member(obj, key); v && v->IsBool()) out = v->GetBool();
        }

        void ReadFloat(Value const& obj, char const* key, float& out) {
            if (auto v = Member(obj, key); v && v->IsNumber()) out = v->GetFloat();
        }

        void ReadInt(Value const& obj, char const* key, int& out) {
            if (auto v = Member(obj, key); v && v->IsNumber()) out = int(v->GetDouble());
        }

        void ReadVec3(Value const& obj, char const* key, float (&out)[3]) {
            auto v = Member(obj, key);
            if (!v || !v->IsObject()) return;
            ReadFloat(*v, "x", out[0]);
            ReadFloat(*v, "y", out[1]);
            ReadFloat(*v, "z", out[2]);
        }

        // Newtonsoft's StringEnumConverter: a case-insensitive name or the number. Camera2 also
        // migrated some settings from bools, which map to 0 and 1.
        template <typename E, size_t N>
        void ReadEnum(Value const& obj, char const* key, char const* const (&names)[N], E& out) {
            auto v = Member(obj, key);
            if (!v) return;
            if (v->IsString()) {
                for (size_t i = 0; i < N; i++)
                    if (strcasecmp(v->GetString(), names[i]) == 0) out = E(i);
            } else if (v->IsInt() && v->GetInt() >= 0 && size_t(v->GetInt()) < N) {
                out = E(v->GetInt());
            } else if (v->IsBool()) {
                out = E(v->GetBool() ? 1 : 0);
            }
        }

        void ReadRange(Value const& obj, char const* key, Range& out) {
            if (auto v = Member(obj, key); v && v->IsString()) out = ParseRange(v->GetString());
        }

        constexpr char const* kTypes[] = {"FirstPerson", "Attached", "Positionable"};
        constexpr char const* kWalls[] = {"Visible", "Transparent", "Hidden"};
        constexpr char const* kNotes[] = {"Hidden", "Visible", "ForceCustomNotes"};
        constexpr char const* kAvatar[] = {"Hidden", "Visible", "ForceVisibleInFP"};
    }

    Range ParseRange(std::string const& text) {
        Range r;
        auto colon = text.find(':');
        std::string const lo = text.substr(0, colon);
        std::string const hi = colon == std::string::npos ? "" : text.substr(colon + 1);
        char* end = nullptr;
        // strtof also reads "Infinity" and "-Infinity", which is how .NET writes them.
        if (!lo.empty()) {
            float v = std::strtof(lo.c_str(), &end);
            if (end != lo.c_str()) r.min = v;
        }
        if (!hi.empty()) {
            float v = std::strtof(hi.c_str(), &end);
            if (end != hi.c_str()) r.max = v;
        }
        return r;
    }

    std::optional<CameraConfig> ParseCamera(std::string const& name, std::string const& json, std::string* error) {
        rapidjson::Document doc;
        doc.Parse(json.c_str());
        if (doc.HasParseError() || !doc.IsObject()) {
            if (error) *error = "not a JSON object";
            return std::nullopt;
        }
        CameraConfig c;
        c.name = name;
        ReadEnum(doc, "type", kTypes, c.type);
        ReadFloat(doc, "FOV", c.fov);
        ReadInt(doc, "layer", c.layer);
        ReadBool(doc, "orthographic", c.orthographic);
        ReadFloat(doc, "farZ", c.farZ);
        ReadFloat(doc, "nearZ", c.nearZ);
        // Camera2 bumps any saved far plane of 1000+ to 5000, the game's own.
        if (c.farZ >= 1000.0f) c.farZ = 5000.0f;

        if (auto v = Member(doc, "visibleObjects"); v && v->IsObject()) {
            auto& o = c.visible;
            ReadEnum(*v, "Walls", kWalls, o.walls);
            ReadBool(*v, "Debris", o.debris);
            ReadBool(*v, "UI", o.ui);
            ReadEnum(*v, "Avatar", kAvatar, o.avatar);
            ReadBool(*v, "Floor", o.floor);
            ReadBool(*v, "CutParticles", o.cutParticles);
            ReadEnum(*v, "Notes", kNotes, o.notes);
            ReadBool(*v, "EverythingElse", o.everythingElse);
            ReadBool(*v, "Sabers", o.sabers);
        }
        if (auto v = Member(doc, "viewRect"); v && v->IsObject()) {
            ReadFloat(*v, "x", c.viewRect.x);
            ReadFloat(*v, "y", c.viewRect.y);
            ReadFloat(*v, "width", c.viewRect.width);
            ReadFloat(*v, "height", c.viewRect.height);
        }
        if (auto v = Member(doc, "Smoothfollow"); v && v->IsObject()) {
            auto& s = c.smoothFollow;
            ReadFloat(*v, "position", s.position);
            ReadFloat(*v, "rotation", s.rotation);
            ReadBool(*v, "pivotingOffset", s.pivotingOffset);
            if (auto l = Member(*v, "limits"); l && l->IsObject()) {
                ReadRange(*l, "pos_x", s.posX);
                ReadRange(*l, "pos_y", s.posY);
                ReadRange(*l, "pos_z", s.posZ);
                ReadRange(*l, "rot_x", s.rotX);
                ReadRange(*l, "rot_y", s.rotY);
                ReadRange(*l, "rot_z", s.rotZ);
            }
        }
        if (auto v = Member(doc, "Follow360"); v && v->IsObject()) {
            ReadBool(*v, "enabled", c.follow360.enabled);
            ReadFloat(*v, "smoothing", c.follow360.smoothing);
        }
        if (auto v = Member(doc, "MovementScript"); v && v->IsObject()) {
            if (auto list = Member(*v, "scriptList"); list && list->IsArray())
                for (auto& s : list->GetArray())
                    if (s.IsString()) c.movement.scripts.emplace_back(s.GetString());
            ReadBool(*v, "fromOrigin", c.movement.fromOrigin);
        }
        ReadVec3(doc, "targetPos", c.targetPos);
        ReadVec3(doc, "targetRot", c.targetRot);
        return c;
    }

    std::string DefaultCameraJson() {
        return R"({
  "type": "Positionable",
  "FOV": 70.0,
  "layer": 1,
  "visibleObjects": {
    "Walls": "Visible",
    "Debris": true,
    "UI": true,
    "Avatar": "Visible",
    "Floor": true,
    "CutParticles": true,
    "Notes": "Visible",
    "EverythingElse": true,
    "Sabers": true
  },
  "viewRect": { "x": 0.0, "y": 0.0, "width": 1.0, "height": 1.0, "locked": false },
  "Follow360": { "enabled": true, "smoothing": 10.0 },
  "targetPos": { "x": 0.0, "y": 1.8, "z": -2.8 },
  "targetRot": { "x": 12.0, "y": 0.0, "z": 0.0 },
  "MovementScript": { "scriptList": [], "fromOrigin": true, "enableInMenu": false }
}
)";
    }
}
