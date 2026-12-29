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

// A reader chooses two independent policies. The optional text clock is
// prepared once from immutable source data, before scene projection begins.
struct StoryStage {
    using Json = nlohmann::json;
    using TextClock = std::function<double(const Json& line)>;
    using PrepareText = TextClock (*)(const Json& document,double charactersPerSecond);

    std::function<std::shared_ptr<const IStoryProjection>(const StoryDocument&)> project;
    PrepareText prepareText = nullptr;
    explicit operator bool() const noexcept { return static_cast<bool>(project); }
};
std::shared_ptr<const IStoryProjection> programProjection(const StoryDocument&);
nlohmann::json stageActions(const narrative::NarrativeProgram&,const std::string& node,double seconds);

} // namespace azurerender::story
