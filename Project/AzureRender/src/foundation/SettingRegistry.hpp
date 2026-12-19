#pragma once
#include <nlohmann/json.hpp>
#include <array>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <thread>
#include <vector>
namespace azurerender {
enum class SettingSource { Default, DefaultFile, UserFile, Project, CommandLine, Console };
const char* settingSourceName(SettingSource source);
struct SettingDescriptor {
    std::string name, description;
    nlohmann::json defaultValue;
    std::optional<double> minimum, maximum;
    bool readOnly=false, persistent=false, startupOnly=false;
    bool editorVisible=true;
};
struct SettingResult { bool passed=false; std::string diagnostic; };
class SettingRegistry {
public:
    SettingRegistry()=default;
    SettingRegistry(const SettingRegistry&)=delete;
    SettingRegistry& operator=(const SettingRegistry&)=delete;
    using Json=nlohmann::json;
    void add(SettingDescriptor descriptor);
    // A startup selector supplies defaults for unset fields. -1 preserves the
    // original declarations. Saving a layer only writes explicit assignments.
    void addPreset(std::string selector, std::string description, const std::vector<Json>& rows);
    SettingResult set(const std::string& name, Json value, SettingSource source);
    SettingResult reset(const std::string& name, SettingSource source);
    // Project edits for startup presets affect persistence and the pending
    // preview only. They never replace resources in the running renderer.
    SettingResult stageProjectRestart(const std::string& name, std::optional<Json> value);
    SettingResult replaceLayer(const Json& values, SettingSource source, bool stageProjectPresets = false);
    void applyPending();
    void start();
    std::uint64_t revision() const {checkThread();return revision_;}
    Json get(const std::string& name) const;
    SettingSource source(const std::string& name) const;
    Json describe(const std::string& search={}) const;
    std::shared_ptr<const Json> descriptionSnapshot() const;
    void saveUser(const std::filesystem::path& path) const;
    void saveLayer(const std::filesystem::path& path,SettingSource source) const;
    SettingResult load(const std::filesystem::path& path, SettingSource source);
private:
    struct Preset {
        std::string selector;
        std::vector<Json> values;
    };
    struct Entry {
        SettingDescriptor descriptor;
        std::array<std::optional<Json>,6> layers, pending;
        std::shared_ptr<const Preset> preset;
        bool selector = false;
        bool projectRestart() const noexcept {
            return descriptor.startupOnly && descriptor.persistent && !descriptor.readOnly && (selector || preset);
        }
    };
    struct Resolved {
        const Json& value;
        SettingSource source;
        bool inherited;
    };
    Resolved resolveEntry(const Entry& entry, bool pending) const;
    std::map<std::string,Entry> entries_;
    std::thread::id owner_=std::this_thread::get_id();
    bool started_=false;
    std::uint64_t revision_=0;
    mutable std::shared_ptr<const Json> descriptions_;
    void checkThread() const;
    void validate(const Entry& entry, const Json& value, SettingSource source, bool stageProjectPresets = false) const;
};
}
