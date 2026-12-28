#include "Scenes.hpp"

#include <algorithm>

#include "JsonFile.hpp"

namespace BeatCam {
    namespace {
        std::vector<std::string> Names(rapidjson::Value const& list) {
            std::vector<std::string> out;
            if (list.IsArray())
                for (auto& v : list.GetArray())
                    if (v.IsString()) out.emplace_back(v.GetString());
            return out;
        }
    }

    ScenesConfig ParseScenes(std::string const& json) {
        ScenesConfig c;
        rapidjson::Document doc;
        doc.Parse(json.data(), json.size());
        c.usable = !doc.HasParseError() && doc.IsObject();
        if (!c.usable) return c;
        if (auto group = JsonFile::Member(doc, "scenes"); group && group->IsObject()) {
            for (auto& m : group->GetObject())
                for (size_t i = 0; i < std::size(kSceneNames); i++)
                    if (m.name.GetString() == std::string_view(kSceneNames[i])) c.scenes[SceneType(i)] = Names(m.value);
        } else if (group) c.usable = false;
        if (auto group = JsonFile::Member(doc, "customScenes"); group && group->IsObject()) {
            for (auto& m : group->GetObject()) c.customScenes[m.name.GetString()] = Names(m.value);
        } else if (group) c.usable = false;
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
                    if (std::ranges::contains(existing, name) && !std::ranges::contains(out, name)) out.push_back(name);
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
