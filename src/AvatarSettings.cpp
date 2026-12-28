#include "AvatarSettings.hpp"

#include <algorithm>
#include <cmath>

namespace BeatCam {
    float SnapAvatarScale(double scale) {
        return float(std::round(std::clamp(scale, double(kAvatarScaleMin), double(kAvatarScaleMax)) * 10) / 10);
    }

    AvatarSettings ReadAvatar(rapidjson::Value const& config) {
        AvatarSettings s;
        auto const avatar = JsonFile::Member(config, "avatar");
        if (!avatar || !avatar->IsObject()) return s;
        JsonFile::ReadBool(*avatar, "enabled", s.enabled);
        auto choice = [&]<typename T>(char const* key, T& value, T last) {
            int number = int(value);
            JsonFile::ReadInt(*avatar, key, number, 0, int(last));
            value = T(number);
        };
        choice("showIn", s.showIn, AvatarContext::MenusAndGameplay);
        choice("glasses", s.glasses, AvatarGlasses::Sunglasses);
        choice("facialHair", s.facialHair, AvatarFacialHair::Moustache2);
        if (auto scale = JsonFile::Member(*avatar, "scale"); scale && scale->IsNumber()) s.scale = SnapAvatarScale(scale->GetDouble());
        for (size_t viewer = 0; viewer < s.parts.size(); ++viewer) {
            auto const parts = JsonFile::Member(*avatar, kAvatarViewerKeys[viewer]);
            if (!parts || !parts->IsObject()) continue;
            for (size_t part = 0; part < s.parts[viewer].size(); ++part)
                JsonFile::ReadBool(*parts, kAvatarPartKeys[part], s.parts[viewer][part]);
        }
        return s;
    }

    void WriteAvatar(rapidjson::Document& config, AvatarSettings const& settings) {
        auto& a = config.GetAllocator();
        auto& avatar = JsonFile::Object(config, "avatar", a);
        JsonFile::Set(avatar, "enabled", rapidjson::Value(settings.enabled), a);
        JsonFile::Set(avatar, "showIn", rapidjson::Value(int(settings.showIn)), a);
        JsonFile::Set(avatar, "scale", rapidjson::Value(std::round(settings.scale * 10.0) / 10), a);
        JsonFile::Set(avatar, "glasses", rapidjson::Value(int(settings.glasses)), a);
        JsonFile::Set(avatar, "facialHair", rapidjson::Value(int(settings.facialHair)), a);
        for (size_t viewer = 0; viewer < settings.parts.size(); ++viewer) {
            auto& parts = JsonFile::Object(avatar, kAvatarViewerKeys[viewer], a);
            for (size_t part = 0; part < settings.parts[viewer].size(); ++part)
                JsonFile::Set(parts, kAvatarPartKeys[part], rapidjson::Value(settings.parts[viewer][part]), a);
        }
    }
}
