#pragma once

#include <nlohmann/json_fwd.hpp>
#include <string>

namespace azurerender {
struct Layered2DScene;
namespace story {

nlohmann::json castPlan(const nlohmann::json& document, const Layered2DScene& scene,
                        const std::string& source);
nlohmann::json copyCast(const nlohmann::json& document, const Layered2DScene& scene,
                        const nlohmann::json& request);
void editCastPlacement(const nlohmann::json& document, nlohmann::json& node,
                       const nlohmann::json& request);

} // namespace story
} // namespace azurerender
