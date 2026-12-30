#pragma once

#include <cstdint>
#include <iosfwd>
#include <nlohmann/json_fwd.hpp>
#include <string>
#include <vulkan/vulkan.h>

namespace azurerender {
class SettingRegistry;
struct BloomSettings;

enum class BloomReconstruction : std::uint32_t { Normalized, Progressive, ProgressiveWide };

// Allocation settings are fixed for the lifetime of a view generation.
// Threshold, strength, knee and spread still come from the blended volume.
struct BloomConfiguration {
    unsigned levels = 0;
    VkDeviceSize budget = 0;
    float spread = .6F;
    bool wide = false;
    BloomReconstruction reconstruction = BloomReconstruction::Normalized;
    unsigned resolution = 1;

    static void registerSettings(SettingRegistry&);
    static BloomConfiguration read(const SettingRegistry&);
};

struct BloomStatus {
    BloomConfiguration requested;
    std::string fallback;
    VkExtent2D base{};
    VkDeviceSize bytes = 0, allocated = 0;
    unsigned spread = 0, availableLevels = 0, appliedLevels = 0;
    bool wide = false;

    float scatter() const noexcept {
        if (!availableLevels) return .6F;
        return requested.reconstruction == BloomReconstruction::Normalized ? spread / 255.F : requested.spread;
    }
    nlohmann::json report(const BloomSettings&) const;
    void appendCaptureKey(std::ostream&, const BloomSettings&) const;
    void writeCapture(std::ostream&, const BloomSettings&) const;
};
} // namespace azurerender
