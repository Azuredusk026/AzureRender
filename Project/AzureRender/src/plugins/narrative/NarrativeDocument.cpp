#include "NarrativeDocument.hpp"
#include "editor/EditorSession.hpp"
#include <stdexcept>
#include <utility>

namespace azurerender::narrative {
story::StorySourceSession& source(EditorSession& session) {
    return session.documentService<Document>().source;
}
StorySequencePreview& sequence(EditorSession& session) {
    return session.documentService<Document>().sequence;
}

PreviewDraft::PreviewDraft(EditorSession& session)
    : owner_(session.documentService<Document>().weak_from_this()), original_(sequence(session)) {}

PreviewDraft::~PreviewDraft() {
    if (auto doc=owner_.lock(); doc && sample_ && doc->sequence.graph()==sample_)
        doc->sequence=std::move(original_);
}

bool PreviewDraft::current() const {
    auto doc=owner_.lock();
    return doc && sample_ && doc->sequence.graph()==sample_;
}

void PreviewDraft::project(nlohmann::json candidate,double seconds) {
    auto doc=owner_.lock();
    if (!doc || doc->sequence.graph()!=(sample_ ? sample_ : original_.graph()))
        throw std::invalid_argument("The document changed during the gesture");
    auto cursor=original_.cursor();
    cursor.seconds=seconds;
    doc->sequence.reload(std::move(candidate),cursor);
    sample_=doc->sequence.graph();
}

bool playFrom(EditorSession& session, const std::string& node) {
    const auto& cursor = sequence(session).cursor();
    const auto seconds = node == cursor.id ? cursor.seconds : 0.;
    return static_cast<bool>(session.edit("story.preview.play", {{"node", node}, {"seconds", seconds}}));
}
} // namespace azurerender::narrative
