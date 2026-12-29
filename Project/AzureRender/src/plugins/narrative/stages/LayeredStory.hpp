#pragma once

#include "plugins/narrative/document/StoryStage.hpp"
#include "assets/Layered2DState.hpp"

namespace azurerender::story {
StoryStage layeredStory(std::shared_ptr<const Layered2DScene> scene);

class LayeredProjection final : public IStoryProjection {
public:
    LayeredProjection(const StoryDocument& document, const Layered2DScene& scene);
    Json sample(const StoryDocument&,const std::string& id,double seconds) const override;
    Json blend(const StoryDocument&,const std::string& id,double seconds,
               const std::string& origin,double originTime,const Json& effect) const override;
    const TimelineCodec* tracks() const override;
    double extent(const Json&) const override;
private:
    std::vector<std::string> castLayers_;
    static void validatePresentation(const StoryDocument&);
    void validateCast(const Json& story, const Layered2DScene& scene);
    void validateNode(const Json& story, const Layered2DScene& scene, const Json& line, double end) const;
};

} // namespace azurerender::story
