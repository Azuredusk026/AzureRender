#pragma once
#include <cstdint>
#include <nlohmann/json_fwd.hpp>

namespace azurerender {
struct RenderGraphSnapshot;
// Shared v2 wire format for file reports and live inspection. No device handles.
nlohmann::json describeRenderGraph(const RenderGraphSnapshot&, std::uint64_t submission);
} // namespace azurerender
