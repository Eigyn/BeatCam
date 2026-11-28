#include "CameraStore.hpp"

#include <filesystem>
#include <fstream>
#include <sstream>

#include "Config.hpp"
#include "logging.hpp"

namespace fs = std::filesystem;

namespace BeatCam {
    namespace {
        std::optional<std::string> ReadFile(fs::path const& path) {
            std::ifstream in(path);
            if (!in) return std::nullopt;
            std::stringstream s;
            s << in.rdbuf();
            return s.str();
        }

        void WriteFile(fs::path const& path, std::string const& text) {
            std::ofstream out(path);
            out << text;
            if (!out) ERROR("Could not write {}", path.string());
        }
    }

    CameraSetup LoadCameraSetup() {
        CameraSetup setup;
        fs::path const root = DataDir();
        fs::path const camsDir = root / "Cameras";
        std::error_code ec;
        fs::create_directories(camsDir, ec);

        auto loadCameras = [&] {
            for (auto const& entry : fs::directory_iterator(camsDir, ec)) {
                if (entry.path().extension() != ".json") continue;
                auto text = ReadFile(entry.path());
                std::string error;
                auto cam = text ? ParseCamera(entry.path().stem().string(), *text, &error) : std::nullopt;
                if (cam) {
                    setup.cameras.push_back(std::move(*cam));
                } else {
                    ERROR("Skipping camera {}: {}", entry.path().filename().string(), text ? error : "unreadable");
                }
            }
        };
        loadCameras();
        if (setup.cameras.empty()) {
            WriteFile(camsDir / "Main.json", DefaultCameraJson());
            INFO("No cameras; wrote the default Cameras/Main.json");
            loadCameras();
        }

        fs::path const scenesPath = root / "Scenes.json";
        auto scenesText = ReadFile(scenesPath);
        if (!scenesText) {
            scenesText = DefaultScenesJson();
            WriteFile(scenesPath, *scenesText);
        }
        setup.scenes = ParseScenes(*scenesText);

        for (auto const& cam : setup.cameras) {
            for (auto const& name : cam.movement.scripts) {
                if (setup.scripts.contains(name)) continue;
                auto text = ReadFile(root / "MovementScripts" / (name + ".json"));
                auto script = text ? ParseMovementScript(*text) : std::nullopt;
                if (script) {
                    setup.scripts.emplace(name, std::move(*script));
                } else {
                    ERROR("Movement script {} (camera {}) is missing or unreadable", name, cam.name);
                }
            }
        }
        return setup;
    }
}
