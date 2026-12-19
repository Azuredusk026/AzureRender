#pragma once

#include <nlohmann/json_fwd.hpp>

namespace azurerender {
class RuntimeLifecycle;
class SystemRegistry;

namespace exploration {
void registerSystems(SystemRegistry& registry);
const nlohmann::json& legacyConfiguration();
void appendObservations(RuntimeLifecycle& runtime, nlohmann::json& report);
} // namespace exploration
} // namespace azurerender
