#pragma once
#include "StoryNodeEdit.hpp"
#include <memory>

namespace azurerender::story {
class LayeredLineInspector;
struct ChoiceDraft;
struct VariableDraft;
struct CastDraft;

// Menu clicks are emitted once, then handled in the panel's ID scope.
// This lets a dialog stay open after the overflow popup has closed.
enum class Tool {
    None, Choices, Variables, Cast, Validate, Export, Translation, Split,
    Open, Revert, Attach, AttachSelected, Refresh, Watch, Expand, Inspector,
    Focus, Pin, Discard, Play, PlayCurrent, Search, Fit
};

bool menuItem(const NodeEdit&,const char* key,const char* name,const char* help,
              bool enabled=true,bool checked=false);

// Dialogs retain only their own unfinished edits. They return a navigation
// request to the caller instead of reaching into its cursor or viewport.
std::string drawChecks(const NodeEdit&,GraphView&,const nlohmann::json& snapshot,bool idle,bool open);
void drawChoices(const NodeEdit&,std::shared_ptr<ChoiceDraft>&,const GraphView&,
                 const nlohmann::json& document,const nlohmann::json& node,bool idle,bool open);
std::string drawVariables(const NodeEdit&,std::shared_ptr<VariableDraft>&,const GraphView&,
                          const nlohmann::json& document,const nlohmann::json& node,bool idle,bool open);
void drawCast(const NodeEdit&,std::shared_ptr<CastDraft>&,LayeredLineInspector&,
              const nlohmann::json& document,const nlohmann::json& node,bool idle,bool open);
void drawWritingTools(const NodeEdit&,const nlohmann::json& snapshot,Tool);
} // namespace azurerender::story
