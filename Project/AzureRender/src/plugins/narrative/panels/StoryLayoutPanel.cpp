#include "plugins/narrative/panels/NarrativeWorkspace.hpp"
#include "plugins/narrative/authoring/StoryLayoutPreview.hpp"
#include "plugins/narrative/authoring/StorySourceSession.hpp"
#include "ui/Widgets.hpp"
#include "ui/localization/Localization.hpp"

#ifdef AZURERENDER_HAS_IMGUI
#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

namespace azurerender {
namespace {
using L=story::StoryLayout;
using Json=nlohmann::json;
const char* label(const char* zh,const char* en) {
    return ui::language()==ui::Language::Chinese ? zh : en;
}
}

GameUiPreview* NarrativeWorkspace::uiPreview() {
    if (storyMode_!=StoryMode::Layout || !storyLayout_ || !storyLayout_->error().empty() ||
        session_->playing() || session_->building() || storyDocumentId_!=session_->context().documentId()) return nullptr;
    return storyLayout_.get();
}

void NarrativeWorkspace::commitStoryLayout(bool reset) {
    auto& s=*storyLayout_;
    if (!reset && (!s.gesture || s.gesture->original==s.gesture->draft)) {s.cancel();return;}
    const auto role=reset ? s.selected : s.gesture->role;
    auto params=Json{{"role",L::roles[role].name},
                     {"expected",reset ? L::current(storySnapshot_.at("document"),role) : s.gesture->expected}};
    if (!reset) {
        auto rect=Json::array();
        for (const auto component : s.gesture->draft)
            rect.push_back(std::round(static_cast<double>(component)*1000000.)/1000000.);
        params["value"]=std::move(rect);
    }
    const auto result=session_->edit("story.layout.edit",params);
    if (!result) {
        storyError_=session_->lastError();
        s.cancel();
        return;
    }
    storyError_.clear();
    storySnapshotRevision_=0;
    s.gesture.reset();
    s.sync(narrative::sequence(*session_));
}

void NarrativeWorkspace::drawStoryLayout(const Json& document) {
    const auto& sequence=narrative::sequence(*session_);
    if (!sequence.graph() || !sequence.frame() || sequence.cursor().id.empty()) {
        storyLayout_.reset();
        ImGui::TextDisabled("%s",label("请选择预览节点。","Select a preview node."));
        return;
    }
    if (!storyLayout_) storyLayout_=std::make_shared<story::LayoutPreview>(sequence);
    auto& s=*storyLayout_;
    s.sync(sequence);
    if (!s.error().empty()) {
        ui::statusText(s.error().c_str(),ui::StatusKind::Error);
        if (ui::button(label("重新载入皮肤","Retry skin"))) s.retry();
        observeWidget("story.layout.retry");
        return;
    }
    if (s.editing() && ImGui::IsKeyPressed(ImGuiKey_Escape)) s.cancel();

    const char* names[]={label("对话框","Dialogue"),label("立绘区","Cast"),label("选项框","Choices"),
                         label("存档按钮","Save"),label("读档按钮","Load")};
    ImGui::Separator();
    for (unsigned i=0; i<L::Count; ++i) {
        if (i) ui::nextToolbarItem(ui::buttonWidth(names[i]));
        const bool disabled=(i==L::Actors && document.at("cast").empty()) ||
                            (i==L::Choices && s.choiceNode().empty());
        if (ui::button(names[i],{ui::ButtonVariant::Default,s.selected==i,disabled})) {
            s.cancel();
            s.selected=static_cast<L::Role>(i);
            if (i==L::Choices && !s.choices()) s.toggleChoices();
        }
        observeWidget(std::string("story.layout.select.")+L::roles[i].name);
    }
    ui::nextToolbarItem(110*dpi_);
    if (ImGui::Checkbox(label("显示边框","Guides"),&s.guides)) s.cancel();
    observeWidget("story.layout.guides");
    ui::nextToolbarItem(100*dpi_);
    ImGui::Checkbox(label("吸附对齐","Snap"),&s.snap);
    observeWidget("story.layout.snap");
    if (!s.choiceNode().empty()) {
        ui::nextToolbarItem(112*dpi_);
        bool show=s.choices();
        if (ImGui::Checkbox(label("显示选项","Show choices"),&show)) s.toggleChoices();
        observeWidget("story.layout.choices");
        if (s.choices() && s.choiceNode()!=s.node()) {
            ui::nextToolbarItem(150*dpi_);
            ImGui::TextDisabled(label("选项取自 %s","Choices from %s"),s.choiceNode().c_str());
        }
    }

    const auto role=s.selected;
    const char* keys[]={label("左","Left"),label("上","Top"),label("宽","Width"),label("高","Height")};
    for (unsigned i=0; i<4; ++i) {
        if (i) ui::nextToolbarItem(143*dpi_);
        const auto current=s.box(role);
        float value=100*current[i];
        const auto limit=i<2 ? 1-current[i+2] : 1-current[i-2];
        ImGui::SetNextItemWidth(86*dpi_);
        const bool changed=ImGui::DragFloat(keys[i],&value,.1F,i<2 ? 0.F : .1F,100*limit,
                                            "%.2f %%",ImGuiSliderFlags_AlwaysClamp);
        observeWidget("story.layout.value."+std::to_string(i));
        if (ImGui::IsItemActivated()) s.begin(-1,{});
        if (changed && s.gesture && s.gesture->handle==-1) {
            auto next=current;
            next[i]=std::clamp(value/100.F,i<2 ? 0.F : .001F,std::max(i<2 ? 0.F : .001F,limit));
            s.adjust(next);
        }
        if (ImGui::IsItemDeactivated() && s.gesture && s.gesture->handle==-1) commitStoryLayout();
    }
    ui::nextToolbarItem(110*dpi_);
    if (ui::button(label("水平居中","Center X"))) {
        auto next=s.box(role);
        s.begin(-1,{});
        next[0]=(1-next[2])*.5F;
        s.adjust(next);
        commitStoryLayout();
    }
    observeWidget("story.layout.center");
    ui::nextToolbarItem(135*dpi_);
    if (ui::button(label("恢复皮肤默认值","Clear override"),{ui::ButtonVariant::Default,false,!s.layout().authored[role]}))
        commitStoryLayout(true);
    observeWidget("story.layout.reset");
    ui::nextToolbarItem(220*dpi_);
    ImGui::TextColored(ui::ThemeTokens::dark().accent,"%s   /   %s",names[role],
                       role==L::Actors ? label("场景画布","Stage canvas") : s.layout().targets[role].c_str());
    const auto factor=[&](const char* caption,const char* field,double original,float low,float high) {
        ui::nextToolbarItem(192*dpi_);
        ImGui::SetNextItemWidth(104*dpi_);
        float value=static_cast<float>(s.style && s.style->field==field ? s.style->draft : original);
        const bool changed=ImGui::DragFloat(caption,&value,.01F,low,high,"%.2f",ImGuiSliderFlags_AlwaysClamp);
        observeWidget(std::string("story.layout.")+field);
        if (ImGui::IsItemActivated()) {
            s.cancel();
            s.style=story::LayoutPreview::StyleChange{field,original,original};
        }
        if (!s.style || s.style->field!=field) return;
        if (changed) s.style->draft=std::round(static_cast<double>(value)*100)/100;
        if (!ImGui::IsItemDeactivated()) return;
        const auto change=*s.style;
        s.style.reset();
        if (change.draft==change.original) return;
        const auto result=session_->edit("story.layout.style",
            {{"field",field},{"expected",change.original},{"value",change.draft}});
        if (!result) storyError_=session_->lastError();
        else { storySnapshotRevision_=0; storyError_.clear(); s.sync(sequence); }
    };
    factor(label("正文字号倍率","Text scale"),"fontScale",s.layout().fontScale,.25F,4.F);
    factor(label("底色不透明度","Panel alpha"),"panelOpacity",s.layout().panelOpacity,0.F,1.F);
    ImGui::TextDisabled("%s",label("拖动区域或边框手柄。松开写入样式，Esc 取消，Alt 暂停吸附。每次操作可独立撤销。",
                                    "Drag a box or a handle. Release to save, Esc to cancel, Alt to bypass snapping. One undo per gesture."));
    if (s.editing()) ImGui::TextDisabled("%s",label("正在预览，尚未写入文件。","Preview in progress. No file written."));
    else ImGui::TextDisabled("%s   /   skin.layout.boxes.%s",
                             document.at("skin").at("ui").get_ref<const std::string&>().c_str(),L::roles[role].name);
}
} // namespace azurerender
#else
namespace azurerender {
GameUiPreview* NarrativeWorkspace::uiPreview() {return nullptr;}
}
#endif
