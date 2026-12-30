#pragma once
#include "StoryNodeEdit.hpp"
#include <memory>

namespace azurerender::story {
class LayeredLineInspector;
struct ChoiceDraft;
struct VariableDraft;
struct CastDraft;

// Dialogs retain only their own unfinished edits. They return a navigation
// request to the caller instead of reaching into its cursor or viewport.
std::string drawChecks(const NodeEdit&,GraphView&,const nlohmann::json& snapshot,bool idle);
void drawChoices(const NodeEdit&,std::shared_ptr<ChoiceDraft>&,const GraphView&,
                 const nlohmann::json& document,const nlohmann::json& node,bool idle);
std::string drawVariables(const NodeEdit&,std::shared_ptr<VariableDraft>&,const GraphView&,
                          const nlohmann::json& document,const nlohmann::json& node,bool idle);
void drawCast(const NodeEdit&,std::shared_ptr<CastDraft>&,LayeredLineInspector&,
              const nlohmann::json& document,const nlohmann::json& node,bool idle);
void drawWritingTools(const NodeEdit&,const nlohmann::json& snapshot);
} // namespace azurerender::story
