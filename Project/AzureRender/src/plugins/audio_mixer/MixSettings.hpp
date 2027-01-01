#pragma once
#include "ecs/AudioMix.hpp"
#include <array>
#include <filesystem>
#include <map>
#include <memory>
#include <nlohmann/json.hpp>

namespace azurerender {
class Project;
class EditorContext;

namespace audio_mixer {
using Json = nlohmann::json;
inline constexpr std::array<const char*,7> buses{"Master","BGM","Ambient","Voice","SFX","UI","Foley"};
std::size_t busIndex(const std::string& name, bool allowMaster = false);
Json controlSchema();

struct Channel {
    float gain = 1.F, pitch = 1.F;
    std::uint32_t lowPassHz = 0, highPassHz = 0;
    bool muted = false;
};

struct MixSettings {
    std::array<Channel,buses.size()> channels;
    std::size_t solo = 0;  // 0 is the master, which has no solo switch.
    game::AudioMix output(std::size_t bus, bool includeSolo = true) const;
    MixSettings changed(const Json& patch) const;
    Json encode() const;
    static MixSettings decode(const Json& data);
};

// Recipes contain bus controls only. They never restore device access or start playback.
class PresetFile {
public:
    const std::string& name() const { return active_->name; }
    bool dirty(const MixSettings& mix) const { return mix.encode() != active_->saved; }
    auto checkpoint() { return [this,file=active_] { active_ = file; }; }
    MixSettings load(const Project& project, const std::string& name);
    void save(EditorContext& context, const std::string& name, const MixSettings& mix);
private:
    // History owns bindings and editable values. Only a successful load or
    // save may change the bytes against which we test for external changes.
    struct Baseline {
        std::filesystem::path path;
        std::string name, bytes;
        Json saved = MixSettings{}.encode();
    };
    std::shared_ptr<Baseline> active_ = std::make_shared<Baseline>();
    std::map<std::filesystem::path,std::weak_ptr<Baseline>> files_;
    void remember(const std::filesystem::path&, const std::string&, std::string bytes, Json saved);
};
}
}
