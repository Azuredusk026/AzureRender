#pragma once

#include <nlohmann/json_fwd.hpp>
#include <array>
#include <cstdint>

namespace azurerender {
struct NodeAnimationFrame;
struct RuntimeServices;

namespace reporting {
nlohmann::json animation(const NodeAnimationFrame&);
nlohmann::json observeGame(const RuntimeServices&, std::uint64_t frame,
                           const std::array<float, 3>& position, const std::array<float, 3>& target);
} // namespace reporting
} // namespace azurerender
