#include "StoryDocument.hpp"
#include "narrative/Stage.hpp"

#include <stdexcept>

namespace azurerender::story {
namespace {
using Json = nlohmann::json;

class ProgramProjection final : public IStoryProjection {
public:
    explicit ProgramProjection(const StoryDocument& document)
        : program_(document.value(),document.catalog(),narrative::NarrativeProgram::Mode::Draft) {}

    const narrative::NarrativeProgram* program() const override { return &program_; }

    Json sample(const StoryDocument&,const std::string& id,double seconds) const override {
        return stageActions(program_,id,seconds);
    }
private:
    narrative::NarrativeProgram program_;
};
} // namespace

Json stageActions(const narrative::NarrativeProgram& program,const std::string& id,double seconds) {
    narrative::Cursor cursor;
    cursor.position = program.entry(id);
    cursor.seconds = seconds;
    auto actions = Json::array();
    for (const auto& key : narrative::sampleStage(program,cursor).actions)
        actions.push_back({{"handler",key.handler},{"params",key.parameters},
                           {"input",key.input},{"time",key.time}});
    return actions;
}

std::shared_ptr<const IStoryProjection> programProjection(const StoryDocument& document) {
    return std::make_shared<const ProgramProjection>(document);
}

Json IStoryProjection::blend(const StoryDocument& document,const std::string& id,double seconds,
                             const std::string&,double,const Json&) const {
    return sample(document,id,seconds);
}

Json StoryDocument::sample(const std::string& id, double seconds) const {
    if (!(seconds >= 0 && seconds <= 86400)) throw std::invalid_argument("Invalid sequence time");
    return projection_->sample(*this,id,seconds);
}

Json StoryDocument::sampleFrom(const std::string& id,double seconds,const std::string& origin,
                               double originTime,const Json& effect) const {
    if (!(seconds >= 0 && seconds <= 86400 && originTime >= 0 && originTime <= 86400))
        throw std::invalid_argument("Invalid transition time");
    return projection_->blend(*this,id,seconds,origin,originTime,effect);
}

} // namespace azurerender::story
