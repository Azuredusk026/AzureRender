#include "MixSettings.hpp"
#include "editor/commands/EditContracts.hpp"
#include "editor/shell/AssetCreation.hpp"
#include "runtime/Project.hpp"
#include <algorithm>
#include <cctype>
#include <fstream>
#include <set>

namespace azurerender::audio_mixer {
namespace fs = std::filesystem;
namespace {
fs::path resolve(const Project& project, const std::string& name) {
    const auto split = name.find(":/");
    if (split == std::string::npos || name.find_first_of("\\\0",0,2) != std::string::npos ||
        !project.mounts.count(name.substr(0,split)))
        throw EditRejection("Choose a preset in the current project.");
    for (const auto& part : fs::u8path(name.substr(split+2)))
        if (part==".." || part==".azure" || part==".git") throw EditRejection("Invalid preset folder.");
    const auto path = project.resolve(name);
    auto extension = path.extension().u8string();
    std::transform(extension.begin(),extension.end(),extension.begin(),[](unsigned char c){return char(std::tolower(c));});
    if (extension != ".azuremix" || !fs::is_directory(path.parent_path()))
        throw EditRejection("Choose an .azuremix file in a project folder.");
    return path;
}

std::string read(const fs::path& path) {
    const auto size = fs::file_size(path);
    if (size > 65536) throw EditRejection("Preset exceeds 64 KiB.");
    std::string bytes(static_cast<std::size_t>(size),'\0');
    std::ifstream stream(path,std::ios::binary);
    if (!stream.read(bytes.data(),static_cast<std::streamsize>(size)) || stream.peek() != EOF)
        throw EditRejection("Unable to read the preset.");
    return bytes;
}

Json parse(const std::string& bytes) {
    std::vector<std::set<std::string>> keys;
    return Json::parse(bytes,[&](int depth,Json::parse_event_t event,Json& value) {
        using Event = Json::parse_event_t;
        if (depth > 4) throw EditRejection("The preset exceeds the nesting limit.");
        if (event == Event::object_start) keys.emplace_back();
        if (event == Event::key && !keys.back().insert(value.get<std::string>()).second)
            throw EditRejection("The preset contains duplicate fields.");
        if (event == Event::object_end) keys.pop_back();
        return true;
    });
}
}

void PresetFile::remember(const fs::path& path, const std::string& name, std::string bytes, Json saved) {
    // Keep one baseline per file while either the binding or undo history uses it.
    for (auto it=files_.begin(); it!=files_.end();) {
        if (it->second.expired()) it=files_.erase(it);
        else ++it;
    }
    auto& entry = files_[path];
    auto file = entry.lock();
    if (!file) {
        file = std::make_shared<Baseline>();
        entry = file;
    }
    *file = {path,name,std::move(bytes),std::move(saved)};
    active_ = std::move(file);
}

MixSettings PresetFile::load(const Project& project, const std::string& name) {
    const auto path = resolve(project,name);
    auto bytes = read(path);
    auto mix = MixSettings::decode(parse(bytes));
    remember(path,name,std::move(bytes),mix.encode());
    return mix;
}

void PresetFile::save(EditorContext& context, const std::string& name, const MixSettings& mix) {
    if (!context.isProject()) throw EditRejection("Open a project to save a preset.");
    const auto& project = context.project();
    const auto path = resolve(project,name);
    const auto replace = path == active_->path;
    const auto validate = [&] {
        if (resolve(project,name) != path || (replace ? read(path) != active_->bytes : asset_creation::occupied(path)))
            throw EditRejection("The preset exists or changed on disk. Reload it or save a new copy.");
    };
    validate();
    auto data = mix.encode();
    auto bytes = data.dump(2)+"\n";
    const auto stage = path.parent_path()/(".mix-"+newDocumentIdentity());
    if (!fs::create_directory(stage)) throw EditRejection("Cannot stage the preset in this folder.");
    const auto payload = stage/"data.tmp";
    const auto backup = stage/"original.tmp";
    std::error_code ec;
    try {
        std::ofstream out(payload,std::ios::binary);
        out.exceptions(std::ios::badbit | std::ios::failbit);
        out.write(bytes.data(),static_cast<std::streamsize>(bytes.size()));
        out.close();
        if (read(payload) != bytes) throw EditRejection("Cannot verify the staged preset.");
        validate();
        if (replace) {
            fs::create_hard_link(path,backup);
            fs::rename(payload,path);
        }
        else fs::create_hard_link(payload,path);
        try {
            asset_creation::indexSource(context,name);
        } catch (...) {
            if (read(path)==bytes) {
                if (replace) fs::rename(backup,path);
                else {
                    fs::remove(path);
                    auto metadata = path;
                    metadata += ".azmeta";
                    fs::remove(metadata,ec);
                }
            }
            throw;
        }
    } catch (...) {
        fs::remove(payload,ec);
        fs::remove(backup,ec);
        fs::remove(stage,ec);
        throw;
    }
    fs::remove(payload,ec);
    fs::remove(backup,ec);
    fs::remove(stage,ec);
    remember(path,name,std::move(bytes),std::move(data));
}
}
