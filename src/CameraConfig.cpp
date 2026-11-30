#include "CameraConfig.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <format>
#include <strings.h>
#include <type_traits>

#include "JsonFile.hpp"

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
            if (auto v = Member(obj, key); v && v->IsNumber() && std::isfinite(v->GetFloat())) out = v->GetFloat();
        }

        void ReadInt(Value const& obj, char const* key, int& out) {
            if (auto v = Member(obj, key); v && v->IsNumber())
                out = int(std::clamp(v->GetDouble(), double(std::numeric_limits<int>::min()), double(std::numeric_limits<int>::max())));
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
            if (end != lo.c_str() && !std::isnan(v)) r.min = v;
        }
        if (!hi.empty()) {
            float v = std::strtof(hi.c_str(), &end);
            if (end != hi.c_str() && !std::isnan(v)) r.max = v;
        }
        return r.min <= r.max && r.min < std::numeric_limits<float>::infinity() &&
                       r.max > -std::numeric_limits<float>::infinity() ? r : Range{};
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

    std::optional<std::string> PatchCameraJson(std::string const& json, CameraConfig const& before, CameraConfig const& after) {
        rapidjson::Document doc;
        doc.Parse(json.data(), json.size());
        if (doc.HasParseError() || !doc.IsObject()) return std::nullopt;
        auto& allocator = doc.GetAllocator();
        auto patch = [&]<typename T>(rapidjson::Value& parent, char const* group, char const* key,
                                     T const& oldValue, T const& newValue) {
            if (oldValue == newValue) return;
            auto& target = group ? JsonFile::Object(parent, group, allocator) : parent;
            rapidjson::Value value;
            if constexpr (std::is_same_v<T, char const*>) value.SetString(newValue, allocator);
            else value = rapidjson::Value(newValue);
            JsonFile::Set(target, key, std::move(value), allocator);
        };
        patch(doc, nullptr, "type", kTypes[int(before.type)], kTypes[int(after.type)]);
        patch(doc, nullptr, "FOV", before.fov, after.fov);
        patch(doc, nullptr, "layer", before.layer, after.layer);
        patch(doc, nullptr, "orthographic", before.orthographic, after.orthographic);
        patch(doc, nullptr, "nearZ", before.nearZ, after.nearZ);
        patch(doc, nullptr, "farZ", before.farZ, after.farZ);
        auto const& b = before.visible;
        auto const& a = after.visible;
        patch(doc, "visibleObjects", "Walls", kWalls[int(b.walls)], kWalls[int(a.walls)]);
        patch(doc, "visibleObjects", "Notes", kNotes[int(b.notes)], kNotes[int(a.notes)]);
        patch(doc, "visibleObjects", "Avatar", kAvatar[int(b.avatar)], kAvatar[int(a.avatar)]);
        patch(doc, "visibleObjects", "Debris", b.debris, a.debris);
        patch(doc, "visibleObjects", "UI", b.ui, a.ui);
        patch(doc, "visibleObjects", "Floor", b.floor, a.floor);
        patch(doc, "visibleObjects", "CutParticles", b.cutParticles, a.cutParticles);
        patch(doc, "visibleObjects", "EverythingElse", b.everythingElse, a.everythingElse);
        patch(doc, "visibleObjects", "Sabers", b.sabers, a.sabers);
        patch(doc, "viewRect", "x", before.viewRect.x, after.viewRect.x);
        patch(doc, "viewRect", "y", before.viewRect.y, after.viewRect.y);
        patch(doc, "viewRect", "width", before.viewRect.width, after.viewRect.width);
        patch(doc, "viewRect", "height", before.viewRect.height, after.viewRect.height);
        patch(doc, "Smoothfollow", "position", before.smoothFollow.position, after.smoothFollow.position);
        patch(doc, "Smoothfollow", "rotation", before.smoothFollow.rotation, after.smoothFollow.rotation);
        patch(doc, "Smoothfollow", "pivotingOffset", before.smoothFollow.pivotingOffset, after.smoothFollow.pivotingOffset);
        patch(doc, "Follow360", "enabled", before.follow360.enabled, after.follow360.enabled);
        patch(doc, "Follow360", "smoothing", before.follow360.smoothing, after.follow360.smoothing);
        patch(doc, "MovementScript", "fromOrigin", before.movement.fromOrigin, after.movement.fromOrigin);
        if (before.movement.scripts != after.movement.scripts) {
            auto& movement = JsonFile::Object(doc, "MovementScript", allocator);
            rapidjson::Value scripts(rapidjson::kArrayType);
            for (auto const& name : after.movement.scripts)
                scripts.PushBack(rapidjson::Value(name.data(), name.size(), allocator), allocator);
            JsonFile::Set(movement, "scriptList", std::move(scripts), allocator);
        }
        auto patchRange = [&](char const* key, Range const& oldRange, Range const& newRange) {
            if (oldRange == newRange) return;
            auto& smooth = JsonFile::Object(doc, "Smoothfollow", allocator);
            auto& limits = JsonFile::Object(smooth, "limits", allocator);
            std::string const value = std::format("{}:{}",
                std::isfinite(newRange.min) ? std::format("{}", newRange.min) : "-Infinity",
                std::isfinite(newRange.max) ? std::format("{}", newRange.max) : "Infinity");
            JsonFile::Set(limits, key, rapidjson::Value(value.data(), value.size(), allocator), allocator);
        };
        patchRange("pos_x", before.smoothFollow.posX, after.smoothFollow.posX);
        patchRange("pos_y", before.smoothFollow.posY, after.smoothFollow.posY);
        patchRange("pos_z", before.smoothFollow.posZ, after.smoothFollow.posZ);
        patchRange("rot_x", before.smoothFollow.rotX, after.smoothFollow.rotX);
        patchRange("rot_y", before.smoothFollow.rotY, after.smoothFollow.rotY);
        patchRange("rot_z", before.smoothFollow.rotZ, after.smoothFollow.rotZ);
        constexpr char const* axes[] = {"x", "y", "z"};
        for (int i = 0; i < 3; ++i) {
            patch(doc, "targetPos", axes[i], before.targetPos[i], after.targetPos[i]);
            patch(doc, "targetRot", axes[i], before.targetRot[i], after.targetRot[i]);
        }
        return JsonFile::Serialize(doc);
    }

    std::optional<std::string> CameraStyleJson(CameraStyle style, int layer) {
        CameraConfig const defaults;
        auto camera = defaults;
        camera.layer = layer;
        camera.viewRect = {0, 0, 1.f / 3, 1.f / 3};

        // The Side and Back styles isolate the play area in a corner of the output.
        if (style == CameraStyle::Side || style == CameraStyle::Back) {
            camera.type = CameraType::Positionable;
            camera.visible.walls = WallVisibility::Hidden;
            camera.visible.debris = false;
            camera.visible.ui = false;
            camera.visible.floor = false;
            camera.visible.cutParticles = false;
        }

        switch (style) {
            case CameraStyle::Default: break;
            case CameraStyle::Side:
                camera.fov = 75;
                camera.viewRect = {0, 0, .195f, .395f};
                std::ranges::copy(std::array{3.f, 1.2f, 0.f}, camera.targetPos);
                camera.targetRot[1] = -90;
                camera.farZ = 10;
                break;
            case CameraStyle::Back:
                camera.fov = 42;
                camera.viewRect = {.8f, 0, .2f, .3f};
                std::ranges::copy(std::array{0.f, 1.5f, -1.3f}, camera.targetPos);
                camera.farZ = 6;
                camera.orthographic = true;
                break;
            case CameraStyle::ThirdPerson:
                camera.type = CameraType::Positionable;
                camera.fov = 75;
                std::ranges::copy(std::array{1.93f, 2.32f, -2.45f}, camera.targetPos);
                std::ranges::copy(std::array{16.48f, 335.78f, .81f}, camera.targetRot);
                break;
            case CameraStyle::Avatar:
                camera.fov = 75;
                std::ranges::copy(std::array{0.f, -.1f, .5f}, camera.targetPos);
                camera.targetRot[1] = 180;
                camera.smoothFollow.position = 8;
                camera.smoothFollow.rotation = 3;
                camera.smoothFollow.rotZ = {0, 0};
                camera.visible.avatar = AvatarVisibility::ForceVisibleInFP;
                camera.visible.ui = false;
                break;
        }
        return PatchCameraJson("{}", defaults, camera);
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
