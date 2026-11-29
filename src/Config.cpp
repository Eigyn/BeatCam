#include "Config.hpp"

#include <algorithm>
#include <filesystem>

#include "Canvas.hpp"
#include "JsonFile.hpp"
#include "logging.hpp"

namespace fs = std::filesystem;

namespace BeatCam {
    std::string const& DataDir() {
        static std::string const dir = "/sdcard/ModData/com.beatgames.beatsaber/Mods/BeatCam/";
        return dir;
    }

    namespace {
        std::string ConfigPath() { return DataDir() + "BeatCam.json"; }

        void ReadBool(rapidjson::Value const& v, char const* key, bool& out) {
            if (v.HasMember(key) && v[key].IsBool()) out = v[key].GetBool();
        }

        template <typename T>
        void ReadNumber(rapidjson::Value const& v, char const* key, T& out, T lo, T hi) {
            if (v.HasMember(key) && v[key].IsNumber())
                out = static_cast<T>(std::clamp(v[key].GetDouble(), double(lo), double(hi)));
        }
    }

    bool SaveConfig(Config const& c) {
        rapidjson::Document doc(rapidjson::kObjectType);
        if (auto text = JsonFile::Read(ConfigPath())) {
            doc.Parse(text->data(), text->size());
            if (doc.HasParseError() || !doc.IsObject()) return false;
        } else {
            std::error_code ec;
            if (fs::exists(ConfigPath(), ec) || ec) return false;
        }
        auto& a = doc.GetAllocator();
        auto set = [&](char const* key, auto value) { JsonFile::Set(doc, key, rapidjson::Value(value), a); };
        set("enabled", c.enabled);
        set("renderEnabled", c.renderEnabled);
        set("audio", c.audio);
        set("microphone", c.microphone);
        set("gameVolume", c.gameVolume);
        set("microphoneVolume", c.microphoneVolume);
        set("preview", int(c.preview));
        set("portraitCapture", c.portraitCapture);
        set("showPortrait", c.showPortrait);
        set("width", c.width);
        set("height", c.height);
        set("fps", c.fps);
        set("bitrate", c.bitrate);
        JsonFile::Set(doc, "outputDir", rapidjson::Value(c.outputDir.c_str(), a), a);
        return JsonFile::Write(ConfigPath(), doc);
    }

    bool ResetConfig() {
        std::error_code ec;
        fs::remove(ConfigPath(), ec);
        if (ec) {
            ERROR("Could not remove {}: {}", ConfigPath(), ec.message());
            return false;
        }
        return SaveConfig(Config{});
    }

    Config LoadConfig() {
        Config c;
        std::error_code ec;
        fs::create_directories(DataDir(), ec);

        auto text = JsonFile::Read(ConfigPath());
        if (!text) {
            if (!fs::exists(ConfigPath(), ec) && !ec && SaveConfig(c))
                INFO("Wrote default config to {}", ConfigPath());
            return c;
        }

        rapidjson::Document doc;
        doc.Parse(text->data(), text->size());
        if (doc.HasParseError() || !doc.IsObject()) {
            // Keep the user's file for inspection instead of overwriting it.
            auto backup = ConfigPath() + ".corrupted";
            for (int i = 1; fs::exists(backup, ec) && !ec; ++i)
                backup = ConfigPath() + ".corrupted." + std::to_string(i);
            if (!ec) fs::rename(ConfigPath(), backup, ec);
            if (!ec) {
                SaveConfig(c);
                ERROR("BeatCam.json did not parse; saved the original to {}", backup);
            } else {
                ERROR("BeatCam.json did not parse and could not be moved: {}", ec.message());
            }
            return c;
        }

        ReadBool(doc, "enabled", c.enabled);
        ReadBool(doc, "renderEnabled", c.renderEnabled);
        ReadBool(doc, "audio", c.audio);
        ReadBool(doc, "microphone", c.microphone);
        ReadNumber(doc, "gameVolume", c.gameVolume, 0, 100);
        ReadNumber(doc, "microphoneVolume", c.microphoneVolume, 0, 400);
        int preview = 0;
        ReadNumber(doc, "preview", preview, 0, int(PreviewVisibility::MenusAndSongs));
        c.preview = PreviewVisibility(preview);
        ReadBool(doc, "portraitCapture", c.portraitCapture);
        ReadBool(doc, "showPortrait", c.showPortrait);
        ReadNumber(doc, "height", c.height, 240, 1440);
        ReadNumber(doc, "fps", c.fps, 1, 72);
        ReadNumber(doc, "bitrate", c.bitrate, 1'000'000, 40'000'000);
        if (doc.HasMember("outputDir") && doc["outputDir"].IsString()) c.outputDir = doc["outputDir"].GetString();

        // The canvas is always one of the presets; an older size becomes the closest one.
        auto const& canvas = CanvasLayout::Nearest(c.height);
        c.width = canvas.width;
        c.height = canvas.height;
        return c;
    }
}
