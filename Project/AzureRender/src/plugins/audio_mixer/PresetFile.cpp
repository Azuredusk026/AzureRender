#include "MixSettings.hpp"
#include "editor/commands/EditContracts.hpp"
#include "runtime/Project.hpp"
#include <fstream>
#include <set>

namespace azurerender::audio_mixer {
namespace fs = std::filesystem;
namespace {
fs::path resolve(const Project& project, const std::string& name) {
    if (name.find('\0') != std::string::npos || !project.mounts.count(name.substr(0,name.find(":/"))))
        throw EditRejection("请使用工程挂载路径，例如 assets:/default.azuremix");
    const auto path = project.resolve(name);
    if (path.extension() != ".azuremix" || !fs::is_directory(path.parent_path()))
        throw EditRejection("请在现有工程目录内选择 .azuremix 文件");
    return path;
}

std::string read(const fs::path& path) {
    const auto size = fs::file_size(path);
    if (size > 65536) throw EditRejection("混音预设超过 64 KiB");
    std::string bytes(static_cast<std::size_t>(size),'\0');
    std::ifstream stream(path,std::ios::binary);
    if (!stream.read(bytes.data(),static_cast<std::streamsize>(size)) || stream.peek() != EOF)
        throw EditRejection("读取混音预设失败");
    return bytes;
}

Json parse(const std::string& bytes) {
    std::vector<std::set<std::string>> keys;
    return Json::parse(bytes,[&](int depth,Json::parse_event_t event,Json& value) {
        using Event = Json::parse_event_t;
        if (depth > 4) throw EditRejection("混音预设嵌套过深");
        if (event == Event::object_start) keys.emplace_back();
        if (event == Event::key && !keys.back().insert(value.get<std::string>()).second)
            throw EditRejection("混音预设存在重复字段");
        if (event == Event::object_end) keys.pop_back();
        return true;
    });
}
}

MixSettings PresetFile::load(const Project& project, const std::string& name) {
    const auto path = resolve(project,name);
    auto bytes = read(path);
    auto mix = MixSettings::decode(parse(bytes));
    saved_ = mix.encode();
    name_ = name;
    path_ = path;
    bytes_ = std::move(bytes);
    return mix;
}

void PresetFile::save(const Project& project, const std::string& name, const MixSettings& mix) {
    const auto path = resolve(project,name);
    const auto replace = path == path_;
    const auto validate = [&] {
        if (resolve(project,name) != path || (replace ? read(path) != bytes_ : fs::exists(path)))
            throw EditRejection("目标已存在或已经变化，请先读取或选择新文件名");
    };
    validate();
    auto data = mix.encode();
    auto bytes = data.dump(2)+"\n";
    const auto stage = path.parent_path()/(".mix-"+newDocumentIdentity());
    if (!fs::create_directory(stage)) throw EditRejection("无法创建预设暂存目录");
    const auto payload = stage/"data";
    std::error_code ec;
    try {
        std::ofstream out(payload,std::ios::binary);
        out.exceptions(std::ios::badbit | std::ios::failbit);
        out.write(bytes.data(),static_cast<std::streamsize>(bytes.size()));
        out.close();
        if (read(payload) != bytes) throw EditRejection("校验预设写入失败");
        validate();
        if (replace) fs::rename(payload,path);
        else fs::create_hard_link(payload,path);
    } catch (...) {
        fs::remove(payload,ec);
        fs::remove(stage,ec);
        throw;
    }
    fs::remove(payload,ec);
    fs::remove(stage,ec);
    name_ = name;
    path_ = path;
    bytes_ = std::move(bytes);
    saved_ = std::move(data);
}
}
