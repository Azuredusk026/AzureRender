#pragma once

#include <cstdint>
#include <filesystem>

namespace azurerender {

struct RenderGraphSnapshot;

// Called once, after the primary view was recorded. The destination must be new.
void writeRenderGraphReport(const std::filesystem::path& destination, const RenderGraphSnapshot& graph,
                            std::uint64_t submission);

} // namespace azurerender
