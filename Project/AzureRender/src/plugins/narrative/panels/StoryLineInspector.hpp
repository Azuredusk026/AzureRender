#pragma once
#include "StoryNodeEdit.hpp"

namespace azurerender::story {
class LayeredLineInspector {
public:
    using Json = nlohmann::json;
    std::string castId, actor;
    void load(const Json& document, const Json& line);
    void draw(const NodeEdit&, const Json& document, const Json& line);
private:
    void selectPose(const Json& pose);
    void drawCast(const NodeEdit&, const Json& document);
    void drawPose(const NodeEdit&, const Json& document, const Json& line);
    void drawCues(const NodeEdit&,const Json& line);
    std::string preset_, theme_, castName_, castColor_, expression_, audioEntity_;
    float transition_=0, x_=0, y_=0, scale_=1, volume_=1, fade_=0;
};

class LineInspector {
public:
    using Json = nlohmann::json;
    LayeredLineInspector layers;
    void draw(const NodeEdit&, const Json& document, const Json& line, const GraphView&, bool layered, bool dialogueOnly = false);
private:
    void dialogue(const NodeEdit&);
    std::string id_, text_, speaker_;
    std::uint64_t revision_ = 0;
};
} // namespace azurerender::story
