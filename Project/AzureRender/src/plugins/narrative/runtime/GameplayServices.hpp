#pragma once

#include "runtime/SceneServices.hpp"
#include <vector>

namespace azurerender::narrative {
class NarrativeService;
using SceneEndpoints = std::vector<std::pair<std::string,std::shared_ptr<ISceneService>>>;

SceneEndpoints gameplayServices(const std::shared_ptr<NarrativeService>& director);

} // namespace azurerender::narrative
