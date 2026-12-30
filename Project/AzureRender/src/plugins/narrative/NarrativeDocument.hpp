#pragma once

#include "plugins/narrative/authoring/StorySourceSession.hpp"
#include "plugins/narrative/preview/StorySequencePreview.hpp"
#include <memory>

namespace azurerender {
class EditorSession;
class EditRegistry;
struct EditorPanelUi;

namespace narrative {
struct Document : std::enable_shared_from_this<Document> {
    Document(EditorContext& context, EditService& edits, std::shared_ptr<const AuthoringBindings> catalogBindings)
        : source(context, edits, sequence, std::move(catalogBindings)) {}
    StorySequencePreview sequence;
    story::StorySourceSession source;
};

// A gesture may outlive the active tab. It must neither keep a closed
// document alive nor replace an external edit with an older frame.
class PreviewDraft final {
public:
    explicit PreviewDraft(EditorSession&);
    ~PreviewDraft();
    PreviewDraft(const PreviewDraft&) = delete;
    PreviewDraft& operator=(const PreviewDraft&) = delete;
    void project(nlohmann::json candidate,double seconds);
    bool current() const;
private:
    std::weak_ptr<Document> owner_;
    StorySequencePreview original_;
    std::shared_ptr<const story::StoryDocument> sample_;
};

story::StorySourceSession& source(EditorSession&);
StorySequencePreview& sequence(EditorSession&);
bool playFrom(EditorSession&, const std::string& node);
void registerSequenceOperations(EditRegistry&, EditorSession&);
void drawSequence(EditorSession&, const EditorPanelUi&);
} // namespace narrative
} // namespace azurerender
