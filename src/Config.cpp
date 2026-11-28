#include "Config.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "beatsaber-hook/shared/config/rapidjson-utils.hpp"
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
            if (v.HasMember(key) && v[key].IsNumber()) out = std::clamp(static_cast<T>(v[key].GetDouble()), lo, hi);
        }

        void ReadVec3(rapidjson::Value const& v, char const* key, float (&out)[3]) {
            if (!v.HasMember(key) || !v[key].IsArray() || v[key].Size() != 3) return;
            for (int i = 0; i < 3; i++)
                if (v[key][i].IsNumber()) out[i] = v[key][i].GetFloat();
        }
    }

    void SaveConfig(Config const& c) {
        rapidjson::Document doc(rapidjson::kObjectType);
        auto& a = doc.GetAllocator();
        auto vec3 = [&](float const (&v)[3]) {
            rapidjson::Value arr(rapidjson::kArrayType);
            for (float f : v) arr.PushBack(f, a);
            return arr;
        };
        doc.AddMember("enabled", c.enabled, a);
        doc.AddMember("renderEnabled", c.renderEnabled, a);
        doc.AddMember("audio", c.audio, a);
        doc.AddMember("width", c.width, a);
        doc.AddMember("height", c.height, a);
        doc.AddMember("fps", c.fps, a);
        doc.AddMember("bitrate", c.bitrate, a);
        doc.AddMember("fov", c.fov, a);
        doc.AddMember("position", vec3(c.position), a);
        doc.AddMember("rotation", vec3(c.rotation), a);
        doc.AddMember("outputDir", rapidjson::Value(c.outputDir.c_str(), a), a);

        rapidjson::StringBuffer buf;
        rapidjson::PrettyWriter<rapidjson::StringBuffer> writer(buf);
        doc.Accept(writer);
        // Write a temp file and swap it in, so a crash mid-write never leaves half a config.
        std::string const tmp = ConfigPath() + ".tmp";
        {
            std::ofstream out(tmp);
            out << buf.GetString();
            if (!out) {
                ERROR("Could not write {}", tmp);
                return;
            }
        }
        std::error_code ec;
        fs::rename(tmp, ConfigPath(), ec);
        if (ec) ERROR("Could not save {}: {}", ConfigPath(), ec.message());
    }

    Config LoadConfig() {
        Config c;
        std::error_code ec;
        fs::create_directories(DataDir(), ec);

        std::ifstream in(ConfigPath());
        if (!in) {
            SaveConfig(c);
            INFO("Wrote default config to {}", ConfigPath());
            return c;
        }
        std::stringstream text;
        text << in.rdbuf();
        in.close();

        rapidjson::Document doc;
        doc.Parse(text.str().c_str());
        if (doc.HasParseError() || !doc.IsObject()) {
            // Keep the user's file for inspection instead of overwriting it.
            fs::rename(ConfigPath(), ConfigPath() + ".corrupted", ec);
            SaveConfig(c);
            ERROR("BeatCam.json did not parse; moved it to BeatCam.json.corrupted and wrote defaults");
            return c;
        }

        ReadBool(doc, "enabled", c.enabled);
        ReadBool(doc, "renderEnabled", c.renderEnabled);
        ReadBool(doc, "audio", c.audio);
        ReadNumber(doc, "width", c.width, 320, 2560);
        ReadNumber(doc, "height", c.height, 240, 1440);
        ReadNumber(doc, "fps", c.fps, 1, 72);
        ReadNumber(doc, "bitrate", c.bitrate, 1'000'000, 40'000'000);
        ReadNumber(doc, "fov", c.fov, 10.0f, 150.0f);
        ReadVec3(doc, "position", c.position);
        ReadVec3(doc, "rotation", c.rotation);
        if (doc.HasMember("outputDir") && doc["outputDir"].IsString()) c.outputDir = doc["outputDir"].GetString();

        // H.264 encoders want sizes in whole macroblocks.
        c.width &= ~15;
        c.height &= ~15;
        return c;
    }
}
