#include "CameraStore.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <string_view>
#include <tuple>

#include "Config.hpp"
#include "JsonFile.hpp"
#include "logging.hpp"

namespace fs = std::filesystem;

namespace BeatCam {
    namespace {
        std::string selectedCustomScene;

        fs::path CamerasDir() { return fs::path(DataDir()) / "Cameras"; }
        fs::path CameraPath(std::string const& name) { return CamerasDir() / (name + ".json"); }
        fs::path ScenesPath() { return fs::path(DataDir()) / "Scenes.json"; }
        fs::path ScriptsDir() { return fs::path(DataDir()) / "MovementScripts"; }
        fs::path ScriptPath(std::string const& name) { return ScriptsDir() / (name + ".json"); }

        bool SafeComponent(std::string const& name) {
            return !name.empty() && name.find_first_of("/\\") == std::string::npos &&
                   name.find('\0') == std::string::npos;
        }

        bool ValidNewName(std::string const& name) {
            return SafeComponent(name) && name.size() <= 128 && name.front() != ' ' &&
                   name.back() != ' ' && name.back() != '.' && name.find_first_of("<>:\"|?*") == std::string::npos &&
                   std::ranges::none_of(name, [](unsigned char ch) { return ch < 32; });
        }

        bool Exists(fs::path const& path) {
            std::error_code ec;
            auto const status = fs::symlink_status(path, ec);
            return fs::status_known(status) ? fs::exists(status) : bool(ec);
        }

        bool Remove(fs::path const& path) {
            std::error_code ec;
            if (fs::remove(path, ec)) return true;
            ERROR("Could not remove {}: {}", path.string(), ec.message());
            return false;
        }

        bool ReadObject(std::string const& text, rapidjson::Document& doc, fs::path const& path) {
            doc.Parse(text.data(), text.size());
            if (!doc.HasParseError() && doc.IsObject()) return true;
            ERROR("Could not edit {}: expected a JSON object", path.string());
            return false;
        }

        // A Scenes.json the scene toggles can edit: an object whose scene groups, where present, are objects.
        bool UsableScenesJson(std::string const& text) {
            rapidjson::Document doc;
            doc.Parse(text.data(), text.size());
            if (doc.HasParseError() || !doc.IsObject()) return false;
            return std::ranges::all_of(std::array{"scenes", "customScenes"}, [&](char const* key) {
                auto it = doc.FindMember(key);
                return it == doc.MemberEnd() || it->value.IsObject();
            });
        }

        bool CameraReference(rapidjson::Value const& value, std::string const& name) {
            return value.IsString() && std::string_view(value.GetString(), value.GetStringLength()) == name;
        }

        // Write scene references before removing the source, so readers always have a camera to resolve.
        bool ChangeCameraFile(std::string const& name, std::string const& replacement) {
            if (!SafeComponent(name)) return false;
            auto const source = CameraPath(name);
            auto original = JsonFile::Read(source);
            auto const destination = CameraPath(replacement);
            if (!original || (!replacement.empty() && (!ValidNewName(replacement) || Exists(destination)))) return false;

            auto const scenesPath = ScenesPath();
            auto scenes = JsonFile::Read(scenesPath);
            rapidjson::Document doc;
            if (scenes && !ReadObject(*scenes, doc, scenesPath)) return false;
            if (!scenes && Exists(scenesPath)) return false;
            bool changed = false;
            if (scenes) {
                for (auto section : {"scenes", "customScenes"}) {
                    auto it = doc.FindMember(section);
                    if (it == doc.MemberEnd() || !it->value.IsObject()) continue;
                    for (auto& member : it->value.GetObject()) {
                        if (!member.value.IsArray()) continue;
                        auto array = member.value.GetArray();
                        for (auto entry = array.Begin(); entry != array.End();) {
                            if (!CameraReference(*entry, name)) {
                                ++entry;
                                continue;
                            }
                            changed = true;
                            if (replacement.empty()) entry = array.Erase(entry);
                            else {
                                entry->SetString(replacement.data(), replacement.size(), doc.GetAllocator());
                                ++entry;
                            }
                        }
                    }
                }
            }

            bool const rename = !replacement.empty();
            if (rename && !JsonFile::Write(destination, *original)) return false;
            if (changed && !JsonFile::Write(scenesPath, doc)) {
                if (rename) Remove(destination);
                return false;
            }
            if (Remove(source)) return true;
            bool const restored = !changed || JsonFile::Write(scenesPath, *scenes);
            if (rename && restored) Remove(destination);
            return false;
        }

        bool EditScene(char const* section,
                       std::function<bool(rapidjson::Value&, rapidjson::Document::AllocatorType&)> const& edit) {
            auto const path = ScenesPath();
            auto text = JsonFile::Read(path);
            if (!text && Exists(path)) return false;
            rapidjson::Document doc;
            if (!ReadObject(text.value_or(DefaultScenesJson()), doc, path)) return false;
            auto& allocator = doc.GetAllocator();
            auto& group = JsonFile::Object(doc, section, allocator);
            if (!edit(group, allocator)) return false;
            return JsonFile::Write(path, doc);
        }
    }

    CameraSetup LoadCameraSetup() {
        CameraSetup setup;
        auto const camsDir = CamerasDir();
        auto const scenesPath = ScenesPath();
        std::error_code ec;
        bool const created = fs::create_directories(camsDir, ec);
        if (created || (!Exists(scenesPath) && fs::is_empty(camsDir, ec)))
            JsonFile::Write(CameraPath("Main"), DefaultCameraJson());
        for (fs::directory_iterator it(camsDir, ec), end; !ec && it != end; it.increment(ec)) {
            auto const& path = it->path();
            if (path.extension() != ".json") continue;
            auto text = JsonFile::Read(path);
            std::string error;
            auto cam = text ? ParseCamera(path.stem().string(), *text, &error) : std::nullopt;
            if (cam) setup.cameras.push_back(std::move(*cam));
            else ERROR("Skipping camera {}: {}", path.filename().string(), text ? error : "unreadable");
        }
        if (ec) ERROR("Could not list {}: {}", camsDir.string(), ec.message());
        std::ranges::sort(setup.cameras, {}, &CameraConfig::name);

        auto scenes = JsonFile::Read(scenesPath);
        if (scenes && !UsableScenesJson(*scenes)) {
            // One that doesn't parse or has the wrong shape would use every camera, and the scene
            // toggles can't edit it, so keep it for inspection (as BeatCam.json does) and start over
            // from the defaults.
            auto backup = scenesPath;
            backup += ".corrupted";
            for (int i = 1; Exists(backup) && i < 100; ++i) {
                backup = scenesPath;
                backup += ".corrupted." + std::to_string(i);
            }
            ec.clear();
            fs::rename(scenesPath, backup, ec);
            if (ec) {
                ERROR("Scenes.json was unusable and could not be moved: {}", ec.message());
            } else {
                ERROR("Scenes.json was unusable; saved the original to {} and wrote the defaults", backup.string());
                scenes.reset();
            }
        }
        if (!scenes && !Exists(scenesPath)) {
            scenes = DefaultScenesJson();
            JsonFile::Write(scenesPath, *scenes);
        }
        if (scenes) setup.scenes = ParseScenes(*scenes);

        for (auto const& cam : setup.cameras) {
            for (auto const& name : cam.movement.scripts) {
                if (!SafeComponent(name) || setup.scripts.contains(name)) continue;
                auto text = JsonFile::Read(fs::path(DataDir()) / "MovementScripts" / (name + ".json"));
                auto script = text ? ParseMovementScript(*text) : std::nullopt;
                if (script) setup.scripts.emplace(name, std::move(*script));
                else ERROR("Movement script {} (camera {}) is missing or unreadable", name, cam.name);
            }
        }
        return setup;
    }

    std::map<std::string, std::optional<MovementScript>> LoadMovementScripts() {
        std::map<std::string, std::optional<MovementScript>> scripts;
        std::error_code ec;
        for (fs::directory_iterator it(fs::path(DataDir()) / "MovementScripts", ec), end; !ec && it != end; it.increment(ec)) {
            if (it->path().extension() != ".json") continue;
            auto text = JsonFile::Read(it->path());
            scripts[it->path().stem().string()] = text ? ParseMovementScript(*text) : std::nullopt;
        }
        return scripts;
    }

    CameraNameStatus CheckCameraName(std::string const& name) {
        if (!ValidNewName(name)) return CameraNameStatus::Invalid;
        std::error_code ec;
        auto const status = fs::symlink_status(CameraPath(name), ec);
        // symlink_status can set an error code alongside a known not_found status.
        if (fs::status_known(status))
            return fs::exists(status) ? CameraNameStatus::InUse : CameraNameStatus::Available;
        ERROR("Could not check the camera directory: {} ({})", ec.message(), ec.value());
        return CameraNameStatus::Unavailable;
    }

    std::optional<std::string> AddCamera(std::string name, CameraStyle style, int layer) {
        std::error_code ec;
        auto const dir = CamerasDir();
        fs::create_directories(dir, ec);
        if (ec) {
            ERROR("Could not create {}: {}", dir.string(), ec.message());
            return std::nullopt;
        }

        auto const prefix = name.empty() ? [&] {
            switch (style) {
                case CameraStyle::Default: return "Default";
                case CameraStyle::Side: return "Side";
                case CameraStyle::Back: return "Back";
                case CameraStyle::ThirdPerson: return "ThirdPerson";
                case CameraStyle::Avatar: return "Avatar";
            }
            return "Camera";
        }() : nullptr;
        size_t suffix = 2;
        if (prefix) name = prefix;
        auto status = CheckCameraName(name);
        while (prefix && status == CameraNameStatus::InUse) {
            name = prefix + std::to_string(suffix++);
            status = CheckCameraName(name);
        }
        if (status != CameraNameStatus::Available) return std::nullopt;

        auto json = CameraStyleJson(style, layer);
        if (!json || !JsonFile::Write(CameraPath(name), *json)) return std::nullopt;
        return name;
    }

    bool RenameCamera(std::string const& name, std::string const& replacement) {
        return name == replacement || (!replacement.empty() && ChangeCameraFile(name, replacement));
    }

    bool DeleteCamera(std::string const& name) { return ChangeCameraFile(name, ""); }

    bool ResetCameraSetup() {
        std::error_code ec;
        fs::create_directories(CamerasDir(), ec);
        std::vector<fs::path> cameras;
        for (fs::directory_iterator it(CamerasDir(), ec), end; !ec && it != end; it.increment(ec))
            if (it->path().extension() == ".json") cameras.push_back(it->path());
        if (ec) {
            ERROR("Could not list {}: {}", CamerasDir().string(), ec.message());
            return false;
        }
        bool ok = true;
        for (auto const& path : cameras) ok = Remove(path) && ok;
        ok = JsonFile::Write(CameraPath("Main"), DefaultCameraJson()) && ok;
        ok = JsonFile::Write(ScenesPath(), DefaultScenesJson()) && ok;
        selectedCustomScene.clear();
        return ok;
    }

    std::optional<CameraConfig> UpdateCamera(std::string const& name, std::function<void(CameraConfig&)> const& change) {
        if (!SafeComponent(name)) return std::nullopt;
        auto const path = CameraPath(name);
        auto text = JsonFile::Read(path);
        if (!text) return std::nullopt;
        auto before = ParseCamera(name, *text, nullptr);
        if (!before) return std::nullopt;
        auto after = *before;
        change(after);
        auto edited = PatchCameraJson(*text, *before, after);
        if (!edited || !JsonFile::Write(path, *edited)) return std::nullopt;
        return after;
    }

    CameraNameStatus CheckScriptName(std::string const& name) {
        if (!ValidNewName(name)) return CameraNameStatus::Invalid;
        std::error_code ec;
        auto const status = fs::symlink_status(ScriptPath(name), ec);
        if (fs::status_known(status)) return fs::exists(status) ? CameraNameStatus::InUse : CameraNameStatus::Available;
        ERROR("Could not check the movement script directory: {} ({})", ec.message(), ec.value());
        return CameraNameStatus::Unavailable;
    }

    std::optional<std::string> CreateMovementScript() {
        std::error_code ec;
        fs::create_directories(ScriptsDir(), ec);
        auto const json = MovementScriptJson(DefaultMovementScript());
        for (int i = 1; json && i < 1000; ++i) {
            auto const name = "Movement Script " + std::to_string(i);
            auto const status = CheckScriptName(name);
            if (status == CameraNameStatus::InUse) continue;
            if (status != CameraNameStatus::Available || !JsonFile::Write(ScriptPath(name), *json)) break;
            return name;
        }
        return std::nullopt;
    }

    bool SaveMovementScript(std::string const& name, MovementScript const& script) {
        if (!SafeComponent(name)) return false;
        auto const path = ScriptPath(name);
        auto const original = JsonFile::Read(path);
        auto const json = MovementScriptJson(script, original ? &*original : nullptr);
        return json && JsonFile::Write(path, *json);
    }

    std::optional<std::string> CloneMovementScript(std::string const& name) {
        auto const text = SafeComponent(name) ? JsonFile::Read(ScriptPath(name)) : std::nullopt;
        if (!text) return std::nullopt;
        auto copy = name + " - Copy";
        for (int i = 2; CheckScriptName(copy) == CameraNameStatus::InUse && i < 1000; ++i) copy = name + " - Copy " + std::to_string(i);
        if (CheckScriptName(copy) != CameraNameStatus::Available || !JsonFile::Write(ScriptPath(copy), *text)) return std::nullopt;
        return copy;
    }

    namespace {
        // The cameras using a script: renamed to replacement, or dropped when it is empty.
        bool ChangeScriptUsers(std::string const& name, std::string const& replacement) {
            bool saved = true;
            for (auto const& camera : LoadCameraSetup().cameras) {
                if (std::ranges::find(camera.movement.scripts, name) == camera.movement.scripts.end()) continue;
                bool const ok = UpdateCamera(camera.name, [&](CameraConfig& c) {
                    std::erase(c.movement.scripts, name);
                    if (!replacement.empty() && std::ranges::find(c.movement.scripts, replacement) == c.movement.scripts.end())
                        c.movement.scripts.push_back(replacement);
                }).has_value();
                if (!ok) {
                    ERROR("Camera {} still names movement script {}", camera.name, name);
                    saved = false;
                }
            }
            return saved;
        }
    }

    bool RenameMovementScript(std::string const& name, std::string const& replacement) {
        if (name == replacement) return true;
        if (!SafeComponent(name) || CheckScriptName(replacement) != CameraNameStatus::Available) return false;
        auto const text = JsonFile::Read(ScriptPath(name));
        if (!text || !JsonFile::Write(ScriptPath(replacement), *text)) return false;
        if (!ChangeScriptUsers(name, replacement)) {
            ERROR("Script rename was incomplete; kept both {} and {} so camera references remain valid", name, replacement);
            return false;
        }
        return Remove(ScriptPath(name));
    }

    bool DeleteMovementScript(std::string const& name) {
        if (!SafeComponent(name) || !Exists(ScriptPath(name)) || !ChangeScriptUsers(name, "")) return false;
        return Remove(ScriptPath(name));
    }

    bool SetSceneCamera(bool custom, std::string const& scene, std::string const& camera, bool assigned) {
        if (scene.empty() || !SafeComponent(camera) || (assigned && !Exists(CameraPath(camera)))) return false;
        return EditScene(custom ? "customScenes" : "scenes", [&](auto& group, auto& allocator) {
            auto entry = group.FindMember(scene.c_str());
            if (entry == group.MemberEnd()) {
                if (custom) return false;
                JsonFile::Set(group, scene.c_str(), rapidjson::Value(rapidjson::kArrayType), allocator);
                entry = group.FindMember(scene.c_str());
            }
            if (!entry->value.IsArray()) return false;
            auto list = entry->value.GetArray();
            for (auto it = list.Begin(); it != list.End();) {
                if (!CameraReference(*it, camera)) ++it;
                else if (assigned) return true;
                else it = list.Erase(it);
            }
            if (assigned) list.PushBack(rapidjson::Value(camera.data(), camera.size(), allocator), allocator);
            return true;
        });
    }

    bool AddCustomScene(std::string const& name) {
        // "Automatic" is the scene picker's built-in choice, so a scene with that name couldn't be picked.
        if (!ValidNewName(name) || name == "Automatic") return false;
        return EditScene("customScenes", [&](auto& group, auto& allocator) {
            if (group.HasMember(name.c_str())) return false;
            JsonFile::Set(group, name.c_str(), rapidjson::Value(rapidjson::kArrayType), allocator);
            return true;
        });
    }

    std::string const& SelectedCustomScene() { return selectedCustomScene; }
    void SelectCustomScene(std::string name) { selectedCustomScene = std::move(name); }

    std::vector<CameraConfig> CamerasFor(CameraSetup const& setup, std::vector<SceneType> const& candidates) {
        std::vector<std::string> names;
        for (auto const& camera : setup.cameras) names.push_back(camera.name);
        auto select = [&](std::vector<std::string> const& wanted) {
            std::vector<CameraConfig> cameras;
            for (auto const& name : wanted) {
                auto it = std::ranges::find(setup.cameras, name, &CameraConfig::name);
                if (it != setup.cameras.end() && std::ranges::find(cameras, name, &CameraConfig::name) == cameras.end())
                    cameras.push_back(*it);
            }
            return cameras;
        };
        auto active = setup.scenes.customScenes.find(selectedCustomScene);
        auto cameras = active == setup.scenes.customScenes.end() ? std::vector<CameraConfig>{} : select(active->second);
        if (cameras.empty()) cameras = select(ResolveCameras(setup.scenes, candidates, names));
        // Equal layers draw in name order, as the settings preview stacks them.
        std::ranges::sort(cameras, [](auto const& a, auto const& b) { return std::tie(a.layer, a.name) < std::tie(b.layer, b.name); });
        return cameras;
    }
}
