#pragma once
#include "plugins/narrative/authoring/StoryLayout.hpp"
#include "runtime/GameUiPreview.hpp"
#include <memory>
#include <optional>

namespace azurerender {
class LayeredSequencePreview;
namespace story {
class StoryDocument;

// Owned by the editing tab, with immutable snapshots of the workbench
// graph and frame. No runtime, transport, save store or action handler.
class LayoutPreview final : public GameUiPreview {
public:
    using Role=StoryLayout::Role;
    using Rect=StoryLayout::Rect;
    using Point=Layered2DProjection::Point;

    struct Gesture {
        Role role;
        int handle;
        Point start;
        Rect original, draft;
        nlohmann::json expected;
    };
    struct StyleChange {
        std::string field;
        double original, draft;
    };
    explicit LayoutPreview(const LayeredSequencePreview& view);
    void sync(const LayeredSequencePreview& view);
    void begin(int handle,Point pointer);
    void adjust(Rect next);
    void cancel();
    void retry();
    void toggleChoices();
    const Rect& box(Role role) const;
    const StoryLayout& layout() const { return layout_; }
    const std::string& choiceNode() const { return choiceNode_; }
    const std::string& node() const { return node_; }
    const std::string& error() const { return error_; }
    bool choices() const { return choices_ && !choiceNode_.empty(); }

    std::uint64_t revision() const override { return revision_; }
    void apply(GameUi& target, bool mounted) override;
    void failed(const std::string& reason) override;

    Role selected=StoryLayout::Dialog;
    std::optional<Gesture> gesture;
    std::optional<StyleChange> style;
    bool editing() const { return gesture.has_value() || style.has_value(); }
    bool guides=true, snap=true;
    void measure(GameUi& target, Point extent);

private:
    std::shared_ptr<const StoryDocument> document_;
    std::shared_ptr<const Layered2DState> frame_;
    StoryLayout layout_;
    std::array<Rect,StoryLayout::Count> measured_;
    std::vector<std::string> layers_;
    std::string node_, choiceNode_, error_, theme_, color_;
    double fontScale_=1, panelOpacity_=1;
    std::uint64_t revision_=1;
    bool choices_=true, contentDirty_=true, boxesDirty_=true, frameDirty_=true;
    void bind(GameUi& target);
    void pose(GameUi& target);
};
} // namespace story
} // namespace azurerender
