#pragma once

#include "plugins/narrative/authoring/StorySourceSession.hpp"
#include "plugins/narrative/preview/LayeredSequencePreview.hpp"

namespace azurerender {
class EditorSession;
class EditRegistry;
struct EditorPanelUi;

namespace narrative {
struct Document {
    Document(EditorContext& context, EditService& edits) : source(context, edits, sequence) {}
    LayeredSequencePreview sequence;
    story::StorySourceSession source;
};

story::StorySourceSession& source(EditorSession&);
LayeredSequencePreview& sequence(EditorSession&);
bool playFrom(EditorSession&, const std::string& node);
void registerSequenceOperations(EditRegistry&, EditorSession&);
void drawSequence(EditorSession&, const EditorPanelUi&);
} // namespace narrative
} // namespace azurerender
