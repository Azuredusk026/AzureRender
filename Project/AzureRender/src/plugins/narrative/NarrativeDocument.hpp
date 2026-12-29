#pragma once

#include "plugins/narrative/authoring/StorySourceSession.hpp"
#include "plugins/narrative/preview/StorySequencePreview.hpp"

namespace azurerender {
class EditorSession;
class EditRegistry;
struct EditorPanelUi;

namespace narrative {
struct Document {
    Document(EditorContext& context, EditService& edits, std::shared_ptr<const AuthoringBindings> catalogBindings)
        : source(context, edits, sequence, std::move(catalogBindings)) {}
    StorySequencePreview sequence;
    story::StorySourceSession source;
};

story::StorySourceSession& source(EditorSession&);
StorySequencePreview& sequence(EditorSession&);
bool playFrom(EditorSession&, const std::string& node);
void registerSequenceOperations(EditRegistry&, EditorSession&);
void drawSequence(EditorSession&, const EditorPanelUi&);
} // namespace narrative
} // namespace azurerender
