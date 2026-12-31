#pragma once

#include <filesystem>
#include <fstream>

namespace azurerender {
// Read before panel registration, independently of the active project's layout.
class DeveloperToolsPreference {
public:
    explicit DeveloperToolsPreference(const std::filesystem::path& directory)
        : path_(directory / "developer-tools.enabled") {
        std::ifstream file(path_);
        enabled_ = file.get() == '1';
    }

    bool enabled() const noexcept { return enabled_; }

    void save(bool enabled) {
        if (enabled) {
            std::filesystem::create_directories(path_.parent_path());
            std::ofstream file;
            file.exceptions(std::ios::failbit | std::ios::badbit);
            file.open(path_);
            file << "1\n";
            file.close();
        } else {
            std::filesystem::remove(path_);
        }
        enabled_ = enabled;
    }

private:
    std::filesystem::path path_;
    bool enabled_ = false;
};
}
