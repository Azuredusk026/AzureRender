#pragma once

#include "render/sky/WorldEnvironment.hpp"
#include <filesystem>
#include <vector>

namespace azurerender {

struct StudioLight {
    std::string id, group, title, english, name, author, url, license;
    bool hdr = true;
    unsigned width = 0;
    std::uintmax_t bytes = 0;
    std::filesystem::path previewPath;
    std::shared_ptr<const WorldRadiance> radiance;
};

// An immutable per-installation index. No graphics handles, decoded panoramas
// or project state survive in the catalog.
class StudioLightLibrary final {
public:
    explicit StudioLightLibrary(const std::filesystem::path& catalog);
    static const StudioLightLibrary& installed();
    const std::vector<StudioLight>& entries() const noexcept { return entries_; }
    const StudioLight& require(const std::string& id) const;
    void resolve(WorldEnvironment& world) const;

private:
    std::vector<StudioLight> entries_;
};

void resolveStudioLight(WorldEnvironment& world);

} // namespace azurerender
