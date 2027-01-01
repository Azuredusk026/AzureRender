#pragma once
#include "ecs/AudioMix.hpp"
#include <array>
#include <filesystem>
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
    const std::string& name() const { return name_; }
    bool dirty(const MixSettings& mix) const { return mix.encode() != saved_; }
    MixSettings load(const Project& project, const std::string& name);
    void save(EditorContext& context, const std::string& name, const MixSettings& mix);
private:
    std::filesystem::path path_;
    std::string name_, bytes_;
    Json saved_ = MixSettings{}.encode();
};
}
}
