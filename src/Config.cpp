#include "Config.hpp"

#include <filesystem>
#include <utility>

#include "Canvas.hpp"
#include "JsonFile.hpp"
#include "logging.hpp"

namespace fs = std::filesystem;

namespace Qamera2 {
    std::string const& DataDir() {
        static std::string const dir = "/sdcard/ModData/com.beatgames.beatsaber/Mods/Qamera2/";
        return dir;
    }

    namespace {
        std::string ConfigPath() { return DataDir() + "Qamera2.json"; }

        // doc: as ReadConfig left it, so keys Qamera2 doesn't know stay.
        bool SaveConfig(rapidjson::Document& doc, Config const& c) {
            if (!doc.IsObject()) return false;
            auto& a = doc.GetAllocator();
            auto set = [&](char const* key, auto value) { JsonFile::Set(doc, key, rapidjson::Value(value), a); };
            set("enabled", c.enabled);
            set("renderEnabled", c.renderEnabled);
            set("audio", c.audio);
            set("microphone", c.microphone);
            set("gameVolume", c.gameVolume);
            set("microphoneVolume", c.microphoneVolume);
            set("preview", int(c.preview));
            set("cameraNames", c.cameraNames);
            set("portrait", c.portrait);
            set("width", c.width);
            set("height", c.height);
            set("fps", c.fps);
            set("bitrate", c.bitrate);
            JsonFile::Set(doc, "outputDir", rapidjson::Value(c.outputDir.c_str(), a), a);
            WriteAvatar(doc, c.avatar);
            return JsonFile::Write(ConfigPath(), doc);
        }

        // Leaves doc an object only if the file may be written over.
        Config ReadConfig(rapidjson::Document& doc) {
            using JsonFile::ReadBool, JsonFile::ReadInt;
            Config c;
            std::error_code ec;
            auto const path = ConfigPath();
            auto const text = JsonFile::Read(path);
            if (!text) {
                if (fs::exists(path, ec) || ec) return c;
                fs::create_directories(DataDir(), ec);
                doc.SetObject();
                if (SaveConfig(doc, c)) INFO("Wrote default config to {}", path);
                return c;
            }

            doc.Parse(text->data(), text->size());
            if (doc.HasParseError() || !doc.IsObject()) {
                auto backup = path + ".corrupted";
                for (int i = 1; fs::exists(backup, ec) && !ec; ++i) backup = path + ".corrupted." + std::to_string(i);
                if (!ec) fs::rename(path, backup, ec);
                if (!ec) {
                    doc.SetObject();
                    SaveConfig(doc, c);
                    ERROR("Qamera2.json did not parse; saved the original to {}", backup);
                } else {
                    ERROR("Qamera2.json did not parse and could not be moved: {}", ec.message());
                }
                return c;
            }

            ReadBool(doc, "enabled", c.enabled);
            ReadBool(doc, "renderEnabled", c.renderEnabled);
            ReadBool(doc, "audio", c.audio);
            ReadBool(doc, "microphone", c.microphone);
            ReadInt(doc, "gameVolume", c.gameVolume, 0, 100);
            ReadInt(doc, "microphoneVolume", c.microphoneVolume, 0, 400);
            int preview = 0;
            ReadInt(doc, "preview", preview, 0, int(PreviewVisibility::MenusAndSongs));
            c.preview = PreviewVisibility(preview);
            ReadBool(doc, "cameraNames", c.cameraNames);
            ReadBool(doc, "portrait", c.portrait);
            ReadInt(doc, "height", c.height, 240, 1440);
            ReadInt(doc, "fps", c.fps, 1, 60);  // YouTube and Twitch stop at 60
            ReadInt(doc, "bitrate", c.bitrate, 1'000'000, 40'000'000);
            if (auto dir = JsonFile::Member(doc, "outputDir"); dir && dir->IsString()) c.outputDir = dir->GetString();
            c.avatar = ReadAvatar(doc);

            auto const& canvas = CanvasLayout::Nearest(c.height);
            c.width = canvas.width;
            c.height = canvas.height;
            return c;
        }
    }

    void ImportData(fs::path const& from, fs::path const& to) {
        std::error_code ec;
        if (fs::exists(to, ec) || ec || !fs::exists(from, ec)) return;
        // Renamed into place once complete, so a launch cut short never leaves half the settings.
        fs::path const staged = to.string() + ".import";
        fs::remove_all(staged, ec);
        if (!ec) fs::create_directories(staged, ec);
        std::pair<char const*, char const*> const files[]{{"BeatCam.json", "Qamera2.json"}, {"Scenes.json", "Scenes.json"},
                                                          {"Cameras", "Cameras"}, {"MovementScripts", "MovementScripts"}};
        for (auto const& [name, newName] : files)
            if (!ec && fs::exists(from / name, ec)) fs::copy(from / name, staged / newName, fs::copy_options::recursive, ec);
        if (!ec) fs::rename(staged, to, ec);
        if (ec) ERROR("Could not copy the settings from {}: {}", from.string(), ec.message());
        else INFO("Copied the settings from {}", from.string());
    }

    Config LoadConfig() {
        rapidjson::Document doc;
        return ReadConfig(doc);
    }

    std::optional<Config> UpdateConfig(std::function<void(Config&)> const& change) {
        rapidjson::Document doc;
        auto config = ReadConfig(doc);
        change(config);
        if (!SaveConfig(doc, config)) return std::nullopt;
        return config;
    }

    bool ResetConfig() {
        std::error_code ec;
        fs::remove(ConfigPath(), ec);
        if (ec) {
            ERROR("Could not remove {}: {}", ConfigPath(), ec.message());
            return false;
        }
        rapidjson::Document doc(rapidjson::kObjectType);
        return SaveConfig(doc, {});
    }
}
