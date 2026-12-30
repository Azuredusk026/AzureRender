#pragma once

#include "plugins/narrative/document/StoryStage.hpp"
#include "assets/Layered2DState.hpp"
#include "narrative/NarrativeProgram.hpp"

namespace azurerender::story {
// An independent stage may expose its own track codec and asset bindings.
bool hasLayeredTracks(const IStoryProjection& projection);
StoryStage layeredStory(std::shared_ptr<const Layered2DScene> scene);

// Optional source reader for the layered stage. It preserves the authored
// document alongside the portable program. A neutral graph needs no reader.
StoryStage layeredProgram(const nlohmann::json& graph, std::shared_ptr<const Layered2DScene> scene,
                          narrative::NarrativeProgram::Mode mode);

class LayeredProjection final : public IStoryProjection {
public:
    LayeredProjection(const StoryDocument& document, const Layered2DScene& scene,
                      std::shared_ptr<const narrative::NarrativeProgram> program = {});
    const narrative::NarrativeProgram* program() const override { return program_.get(); }
    Json sample(const StoryDocument&,const std::string& id,double seconds) const override;
    Json blend(const StoryDocument&,const std::string& id,double seconds,
               const std::string& origin,double originTime,const Json& effect) const override;
    const TimelineCodec* tracks() const override;
    double extent(const Json&) const override;
private:
    std::shared_ptr<const narrative::NarrativeProgram> program_;
    std::vector<std::string> castLayers_;
    static void validatePresentation(const StoryDocument&);
    void validateCast(const Json& story, const Layered2DScene& scene);
    void validateNode(const Json& story, const Layered2DScene& scene, const Json& line, double end) const;
};

} // namespace azurerender::story
