#include "plugins/narrative/authoring/StoryLayoutPreview.hpp"
#include "plugins/narrative/preview/LayeredSequencePreview.hpp"
#include "runtime/GameUi.hpp"
#include "runtime/UiCaption.hpp"
#include <algorithm>
#include <stdexcept>

namespace azurerender::story {
namespace {
using Json=nlohmann::json;
using L=StoryLayout;
using Rect=L::Rect;

bool hasChoices(const Json& node) {
    return node.contains("choices") && !node.at("choices").empty();
}
}

LayoutPreview::LayoutPreview(const LayeredSequencePreview& view)
    : layout_(view.graph()->value()),measured_(layout_.boxes) {
    sync(view);
}

void LayoutPreview::sync(const LayeredSequencePreview& view) {
    const bool sourceChanged=document_!=view.graph();
    if (sourceChanged || node_!=view.cursor().id) {
        cancel();
        if (sourceChanged) {
            document_=view.graph();
            const auto& story=document_->value();
            const auto previous=layout_;
            layout_=StoryLayout(story);
            measured_=layout_.boxes;
            // Absent overrides fall back to the skin's original computed CSS.
            if (previous.targets!=layout_.targets) ++revision_;
            for (unsigned i=0; i<L::Count; ++i)
                if (previous.authored[i] && !layout_.authored[i]) ++revision_;
            layers_.clear();
            for (const auto& [id,actor] : story.at("cast").items())
                for (const auto& layer : actor.at("layers")) layers_.push_back(layer.get<std::string>());
            error_.clear();
            boxesDirty_=true;
        }
        node_=view.cursor().id;
        choiceNode_.clear();
        if (hasChoices(document_->node(node_))) choiceNode_=node_;
        else for (const auto& item : document_->nodes()) {
            if (hasChoices(document_->node(item.id))) {choiceNode_=item.id;break;}
        }
        contentDirty_=true;
    }
    if (frame_!=view.frame()) { frame_=view.frame(); frameDirty_=true; }
}

void LayoutPreview::begin(int handle,Point pointer) {
    gesture=Gesture{selected,handle,pointer,measured_[selected],measured_[selected],
                    L::current(document_->value(),selected)};
}

void LayoutPreview::adjust(Rect next) {
    if (!gesture || !Layered2DFrame::valid(next) || next==gesture->draft) return;
    gesture->draft=next;
    if (gesture->role==L::Actors) frameDirty_=true;
    else boxesDirty_=true;
}

void LayoutPreview::cancel() {
    style.reset();
    if (!gesture) return;
    if (gesture->role==L::Actors) frameDirty_=true;
    else {
        boxesDirty_=true;
        if (gesture->expected.empty() && gesture->original!=gesture->draft) ++revision_;
    }
    gesture.reset();
}

void LayoutPreview::retry() {
    error_.clear();
    ++revision_;
}

void LayoutPreview::failed(const std::string& reason) {
    cancel();
    error_=reason;
}

void LayoutPreview::toggleChoices() {
    choices_=!choices_;
    contentDirty_=true;
}

const Rect& LayoutPreview::box(Role role) const {
    return gesture && gesture->role==role ? gesture->draft : measured_[role];
}

void LayoutPreview::measure(GameUi& target,Point extent) {
    // Unmodified legacy skins use dp, em, percentages or intrinsic sizes.
    // Pick their actual layout after RmlUi has performed a layout pass.
    if (!target.isPreview() || !error_.empty() || !extent[0] || !extent[1]) return;
    for (unsigned i=0; i<L::Count; ++i) {
        if (i==L::Actors || layout_.authored[i] || (gesture && gesture->role==i) ||
            (i==L::Choices && !choices())) continue;
        auto rect=target.bounds(layout_.targets[i]);
        for (unsigned k=0;k<4;++k) rect[k]/=extent[k%2];
        if (Layered2DFrame::valid(rect)) measured_[i]=rect;
    }
}

void LayoutPreview::bind(GameUi& ui) {
    const auto& story=document_->value();
    const auto& current=document_->node(node_);
    const auto& skin=story.at("skin");
    const auto root=skin.at("root").get<std::string>();
    auto theme=current.value("theme",skin.at("theme").get<std::string>());
    std::string color;
    if (current.contains("speakerActor"))
        color=story.at("cast").at(current.at("speakerActor")).at("color");
    if (!theme_.empty() && theme_!=theme) ui.setClass(root,"vn-theme-"+theme_,false);
    if (!color_.empty() && color_!=color) ui.setClass("vn-speaker","vn-color-"+color_,false);
    ui.setClass(root,"vn-theme-"+theme,true);
    if (!color.empty()) ui.setClass("vn-speaker","vn-color-"+color,true);
    theme_=theme; color_=color;
    ui.setVisible(root,true);
    ui.setText("vn-speaker",document_->speaker(current));
    ui.setText("vn-status","");
    const auto rich=story.contains("player") && story.at("player").value("richText",false);
    UiCaption::Fields fields;
    if (rich && story.contains("variables"))
        for (const auto& [id,v] : story.at("variables").items())
            fields[id]=v.is_string() ? v.get<std::string>() : v.dump();
    const auto& line=current.at("text").get_ref<const std::string&>();
    if (rich) {
        ui.caption("vn-text",line,fields);
        ui.reveal("vn-text",3600.,1000.);
    } else ui.setText("vn-text",line);
    const auto& container=layout_.targets[L::Choices];
    ui.setVisible(container,choices());
    if (!choices()) return;
    const auto& rows=document_->node(choiceNode_).at("choices");
    const bool dynamic=story.contains("player");
    if (dynamic) ui.repeatRows(container,static_cast<unsigned>(rows.size()));
    for (std::size_t i=0; i<rows.size(); ++i) {
        const auto key=std::string(dynamic ? "vn-option-" : "vn-choice-")+std::to_string(i+1);
        const auto& caption=rows[i].at("text").get_ref<const std::string&>();
        ui.setText(key,rich ? UiCaption(caption,fields).text() : caption);
        if (!dynamic) ui.setVisible(key,true);
    }
    if (!dynamic) {
        for (auto i=rows.size(); i<story.value("choiceSlots",rows.size()); ++i)
            ui.setVisible("vn-choice-"+std::to_string(i+1),false);
    }
}

void LayoutPreview::pose(GameUi& target) {
    auto next=*frame_;
    if (gesture && gesture->role==L::Actors && !layers_.empty()) {
        const auto reframe=[&](Layered2DState& state) {
            Layered2DFrame::apply(*target.layers(),state,layers_,layout_.reference,
                                  layout_.boxes[L::Actors],gesture->draft);
        };
        reframe(next);
        if (next.transition) {
            auto previous=std::make_shared<Layered2DState>(*next.transition->outgoing);
            reframe(*previous);
            next.transition->outgoing=std::move(previous);
        }
    }
    target.layeredState()=std::move(next);
}

void LayoutPreview::apply(GameUi& target,bool mounted) {
    if (!target.isPreview() || !frame_) throw std::logic_error("No sampled stage for UI preview");
    if (mounted) {
        fontScale_=panelOpacity_=1;
        theme_.clear();
        color_.clear();
        contentDirty_=boxesDirty_=frameDirty_=true;
    }
    if (contentDirty_) bind(target);
    const double font=style && style->field=="fontScale" ? style->draft : layout_.fontScale;
    const double opacity=style && style->field=="panelOpacity" ? style->draft : layout_.panelOpacity;
    if (fontScale_!=font) {
        target.setStyleFactor("vn-text","font-scale",font);
        fontScale_=font;
    }
    if (panelOpacity_!=opacity) {
        target.setStyleFactor(layout_.targets[L::Dialog],"background-opacity",opacity);
        panelOpacity_=opacity;
    }
    if (boxesDirty_) {
        for (unsigned i=0; i<L::Count; ++i) {
            if (i==L::Actors || !(layout_.authored[i] || (gesture && gesture->role==i))) continue;
            const auto& b=box(static_cast<Role>(i));
            target.setBox(layout_.targets[i],{b[0],b[1],b[2],b[3]});
        }
    }
    if (frameDirty_) pose(target);
    contentDirty_=boxesDirty_=frameDirty_=false;
}
} // namespace azurerender::story
