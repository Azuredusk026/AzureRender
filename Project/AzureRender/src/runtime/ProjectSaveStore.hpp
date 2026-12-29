#pragma once

#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <nlohmann/json.hpp>
#include <string>

namespace azurerender {

enum class SaveContentDirectory { Published, Staging };

// A missing value denotes a protected container. Empty bytes mean no file
// existed. Otherwise the bytes identify the exact record shown to the user.
struct ProjectSaveSnapshot {
    std::optional<std::string> bytes;
    nlohmann::json payload;
};

class ProjectSaveStore final {
public:
    ProjectSaveStore() = default;
    ProjectSaveStore(const std::filesystem::path& root, const std::string& projectId);
    [[nodiscard]] nlohmann::json read(const std::string& slot) const;
    [[nodiscard]] ProjectSaveSnapshot observe(const std::string& slot) const;
    [[nodiscard]] bool publishIfCurrent(const std::string& slot, const std::string& observedBytes,
                                        const nlohmann::json& payload) const;
    void write(const std::string& slot, const nlohmann::json& payload) const;
    [[nodiscard]] bool writeIfUnchanged(const std::string& slot, const nlohmann::json& expected,
                                         const nlohmann::json& payload) const;
    [[nodiscard]] std::filesystem::path contentDirectory(const std::string& name,
        SaveContentDirectory kind = SaveContentDirectory::Published) const;

private:
    [[nodiscard]] ProjectSaveSnapshot observeFile(const std::string& slot) const;
    [[nodiscard]] std::filesystem::path path(const std::string& slot) const;
    bool commit(const std::string& slot, const nlohmann::json& payload,
                const nlohmann::json* expected, const std::string* observedBytes = nullptr) const;
    std::filesystem::path directory_;
    mutable std::mutex sessionMutex_;
    mutable std::map<std::string, nlohmann::json> session_;
};

}
