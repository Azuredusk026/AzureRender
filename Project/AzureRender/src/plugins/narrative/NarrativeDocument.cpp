#include "NarrativeDocument.hpp"
#include "editor/EditorSession.hpp"

namespace azurerender::narrative {
story::StorySourceSession& source(EditorSession& session) {
    return session.documentService<Document>().source;
}
LayeredSequencePreview& sequence(EditorSession& session) {
    return session.documentService<Document>().sequence;
}
bool playFrom(EditorSession& session, const std::string& node) {
    const auto& cursor = sequence(session).cursor();
    const auto seconds = node == cursor.id ? cursor.seconds : 0.;
    return static_cast<bool>(session.edit("story.preview.play", {{"node", node}, {"seconds", seconds}}));
}
} // namespace azurerender::narrative
