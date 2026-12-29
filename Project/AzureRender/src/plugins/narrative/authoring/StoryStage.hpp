#pragma once

#include <functional>
#include <memory>
#include <nlohmann/json.hpp>

namespace azurerender::narrative { class NarrativeProgram; }
namespace azurerender::story {
class StoryDocument;
struct TimelineCodec;

// A projection is compiled for one immutable document. It may own a program
// or a project-specific sampler. It never holds a mutable scene or a script.
class IStoryProjection {
public:
    using Json = nlohmann::json;
    virtual ~IStoryProjection() = default;
    virtual Json sample(const StoryDocument&,const std::string& id,double seconds) const = 0;
    virtual Json blend(const StoryDocument&,const std::string& id,double seconds,
                       const std::string& origin,double originTime,const Json& effect) const;
    virtual const narrative::NarrativeProgram* program() const { return nullptr; }
    virtual const TimelineCodec* tracks() const { return nullptr; }
    virtual double extent(const Json&) const { return 0; }
};
using StoryStage = std::function<std::shared_ptr<const IStoryProjection>(const StoryDocument&)>;
std::shared_ptr<const IStoryProjection> programProjection(const StoryDocument&);

} // namespace azurerender::story
