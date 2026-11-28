#include "JsonFile.hpp"

#include <fstream>
#include <sstream>

#include "logging.hpp"

namespace fs = std::filesystem;

namespace BeatCam::JsonFile {
    std::optional<std::string> Read(fs::path const& path) {
        std::ifstream in(path, std::ios::binary);
        if (!in) return std::nullopt;
        std::ostringstream text;
        text << in.rdbuf();
        if (in.bad()) return std::nullopt;
        return text.str();
    }

    bool Write(fs::path const& path, std::string const& text) {
        auto tmp = path;
        tmp += ".tmp";
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << text;
        out.close();
        std::error_code ec;
        if (out) fs::rename(tmp, path, ec);
        if (out && !ec) return true;
        ERROR("Could not save {}: {}", path.string(), out ? ec.message() : "write failed");
        fs::remove(tmp, ec);
        return false;
    }

    bool Write(fs::path const& path, rapidjson::Document const& document) {
        auto text = Serialize(document);
        return text && Write(path, *text);
    }
}
