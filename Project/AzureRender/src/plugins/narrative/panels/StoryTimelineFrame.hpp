#pragma once

#include "StoryTimelinePanel.hpp"
#include "StoryTimelineLanes.hpp"
#include "StoryNodeEdit.hpp"
#include "plugins/narrative/preview/StorySequencePreview.hpp"
#include "editor/plugins/EditorPluginUi.hpp"

namespace azurerender::story::timeline {
using Json=nlohmann::json;

// Borrowed only for this draw. Lane factories may refer to this frame's
// line and available bindings. The grid and inspector return one edit.
struct Frame {
    const NodeEdit& edit;
    TimelineState& state;
    StorySequencePreview& sequence;
    const Json& line;
    std::vector<std::string> sounds;
    std::vector<TimelineLane> lanes;
    const Json* clip=nullptr;

    void seek(double seconds) const;
    double snap(double seconds) const;
    const TimelineLane* lane(const std::string& name) const;
    std::string actorFor(const std::string& name) const;
    Json request(const std::string& verb) const;
};

struct Change {
    Json selected, action;
    bool open=false, resized=false;
};

struct GridSize { float inspector, height; };
void addLayeredLanes(Frame&,const Json& document);
bool transport(Frame&, Json& snapshot);
void previewControls(const Frame&);
GridSize drawGrid(const Frame&,const Json& document,Change&);
void moveKey(const Frame&,const Json& document,Change&,double secondsPerPixel);
void inspect(const Frame&,GridSize,Change&);
} // namespace azurerender::story::timeline
