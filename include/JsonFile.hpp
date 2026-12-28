#pragma once

#include <algorithm>
#include <filesystem>
#include <limits>
#include <optional>
#include <string>

#include "beatsaber-hook/shared/rapidjson/include/rapidjson/document.h"
#include "beatsaber-hook/shared/rapidjson/include/rapidjson/prettywriter.h"
#include "beatsaber-hook/shared/rapidjson/include/rapidjson/stringbuffer.h"

namespace BeatCam::JsonFile {
    std::optional<std::string> Read(std::filesystem::path const& path);
    bool Write(std::filesystem::path const& path, std::string const& text);
    bool Write(std::filesystem::path const& path, rapidjson::Document const& document);

    inline rapidjson::Value const* Member(rapidjson::Value const& object, char const* key) {
        auto it = object.FindMember(key);
        return it == object.MemberEnd() ? nullptr : &it->value;
    }

    // A missing key, or one of another type, leaves out as it is.
    inline void ReadBool(rapidjson::Value const& object, char const* key, bool& out) {
        if (auto v = Member(object, key); v && v->IsBool()) out = v->GetBool();
    }

    inline void ReadInt(rapidjson::Value const& object, char const* key, int& out, int lo = std::numeric_limits<int>::min(),
                        int hi = std::numeric_limits<int>::max()) {
        if (auto v = Member(object, key); v && v->IsNumber()) out = int(std::clamp(v->GetDouble(), double(lo), double(hi)));
    }

    inline std::optional<std::string> Serialize(rapidjson::Document const& document) {
        rapidjson::StringBuffer text;
        rapidjson::PrettyWriter<rapidjson::StringBuffer> writer(text);
        if (!document.Accept(writer)) return std::nullopt;
        return std::string(text.GetString(), text.GetSize()) + "\n";
    }

    inline rapidjson::Value& Object(rapidjson::Value& parent, char const* key,
                                    rapidjson::Document::AllocatorType& allocator) {
        auto it = parent.FindMember(key);
        if (it == parent.MemberEnd()) {
            parent.AddMember(rapidjson::Value(key, allocator), rapidjson::Value(rapidjson::kObjectType), allocator);
            it = parent.FindMember(key);
        }
        if (!it->value.IsObject()) it->value.SetObject();
        return it->value;
    }

    inline void Set(rapidjson::Value& object, char const* key, rapidjson::Value value,
                    rapidjson::Document::AllocatorType& allocator) {
        auto it = object.FindMember(key);
        if (it == object.MemberEnd()) object.AddMember(rapidjson::Value(key, allocator), value, allocator);
        else it->value = std::move(value);
    }
}
