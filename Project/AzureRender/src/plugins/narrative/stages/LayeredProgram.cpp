#include "LayeredStory.hpp"
#include "plugins/narrative/document/StoryDocument.hpp"

#include <stdexcept>
#include <utility>

namespace azurerender::story {
namespace {
using Json = nlohmann::json;

// The visual projection validates the original records. Remove only fields
// it owns. A misspelling or unavailable player feature must remain an error
// instead of disappearing on the way to the portable graph.
Json instructions(const Json& document) {
    auto graph=document;
    for (const auto* field : {"presets","skin"}) graph.erase(field);
    for (auto& line : graph.at("nodes")) {
        for (const auto* field : {"preset","actors","tracks","timeline","blink","mouth"})
            line.erase(field);
    }
    return graph;
}
} // namespace

StoryStage layeredProgram(const Json& graph,std::shared_ptr<const Layered2DScene> scene,
                          narrative::NarrativeProgram::Mode mode) {
    if (!graph.contains("presets")) return {};
    if (!scene) throw std::invalid_argument("Missing layered program scene");
    return {[scene=std::move(scene),mode](const StoryDocument& document) {
        auto program=std::make_shared<const narrative::NarrativeProgram>(
            instructions(document.value()),document.catalog(),mode);
        return std::make_shared<const LayeredProjection>(document,*scene,std::move(program));
    }};
}

} // namespace azurerender::story
