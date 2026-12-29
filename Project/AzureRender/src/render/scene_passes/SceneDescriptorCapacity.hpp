#pragma once

#include "render/ResourceAccessProfile.hpp"
#include "render/scene_passes/SceneMaterialTable.hpp"
#include <charconv>
#include <limits>
#include <string_view>

namespace azurerender {

inline constexpr std::uint32_t kMaxIndexedMaterialReserve = 16384;

// A reserved range changes the size of the indexed descriptor arrays only.
// It cannot create a material or cause the selected access mode to change.
inline std::uint32_t indexedMaterialReserve(const char* value, std::size_t materials,
                                           const RenderDeviceCapabilities& device,
                                           ResourceAccessRequirements active) {
    const std::string_view text = value ? value : "";
    if (!materials || text.empty() || !device.descriptorIndexingEnabled) return 0;
    std::uint32_t capacity = 0;
    const auto last = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), last, capacity);
    if (parsed.ec != std::errc{} || parsed.ptr != last || capacity > kMaxIndexedMaterialReserve || capacity <= materials)
        return 0;
    constexpr auto block = SceneMaterialTable::materialSlots;
    const auto extra = std::uint64_t{capacity - materials};
    if (active.sampledImageSlots > std::numeric_limits<std::uint64_t>::max() - extra * block)
        return 0;
    active.sampledImageSlots += extra * block;
    if (active.vertexCombinedImageSamplers) {
        if (active.vertexCombinedImageSamplers != materials) return 0;
        active.vertexCombinedImageSamplers = capacity;
    }
    return ResourceAccessProfile::select(device, active).mode == ResourceAccessMode::Indexed ? capacity : 0;
}

} // namespace azurerender
