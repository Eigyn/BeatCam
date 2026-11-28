#include "Scenes.hpp"

#include <algorithm>

#include "beatsaber-hook/shared/rapidjson/include/rapidjson/document.h"

namespace BeatCam {
    namespace {
        std::vector<std::string> Names(rapidjson::Value const& list) {
            std::vector<std::string> out;
            if (list.IsArray())
                for (auto& v : list.GetArray())
                    if (v.IsString()) out.emplace_back(v.GetString());
            return out;
        }

        bool Contains(std::vector<std::string> const& list, std::string const& name) {
            return std::find(list.begin(), list.end(), name) != list.end();
        }
    }

    ScenesConfig ParseScenes(std::string const& json) {
        ScenesConfig c;
        rapidjson::Document doc;
        doc.Parse(json.c_str());
        if (doc.HasParseError() || !doc.IsObject()) return c;
        if (auto it = doc.FindMember("scenes"); it != doc.MemberEnd() && it->value.IsObject()) {
            for (auto& m : it->value.GetObject())
                for (size_t i = 0; i < std::size(kSceneNames); i++)
                    if (m.name.GetString() == std::string_view(kSceneNames[i])) c.scenes[SceneType(i)] = Names(m.value);
        }
        if (auto it = doc.FindMember("customScenes"); it != doc.MemberEnd() && it->value.IsObject()) {
            for (auto& m : it->value.GetObject()) c.customScenes[m.name.GetString()] = Names(m.value);
        }
        return c;
    }

    std::string DefaultScenesJson() {
        std::string s = "{\n  \"scenes\": {\n";
        for (size_t i = 0; i < std::size(kSceneNames); i++)
            s += std::string("    \"") + kSceneNames[i] + "\": []" + (i + 1 < std::size(kSceneNames) ? ",\n" : "\n");
        return s + "  },\n  \"customScenes\": {},\n  \"autoswitchFromCustom\": false\n}\n";
    }

    std::vector<std::string> ResolveCameras(ScenesConfig const& config, std::vector<SceneType> const& candidates,
                                            std::vector<std::string> const& existing) {
        auto existingIn = [&](SceneType type) {
            std::vector<std::string> out;
            if (auto it = config.scenes.find(type); it != config.scenes.end())
                for (auto& name : it->second)
                    if (Contains(existing, name) && !Contains(out, name)) out.push_back(name);
            return out;
        };
        for (auto type : candidates) {
            if (type == SceneType::Menu) break;
            if (auto cams = existingIn(type); !cams.empty()) return cams;
        }
        auto menu = config.scenes.find(SceneType::Menu);
        if (menu == config.scenes.end() || menu->second.empty()) return existing;
        return existingIn(SceneType::Menu);
    }
}
