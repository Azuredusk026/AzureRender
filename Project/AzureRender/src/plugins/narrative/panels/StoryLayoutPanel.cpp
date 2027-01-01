#include "StoryCanvasTools.hpp"
#include "StoryLabels.hpp"
#include "plugins/narrative/NarrativeDocument.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPluginUi.hpp"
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
const char* layoutLabel(const char* zh,const char* en) {
    return story::label(en,zh);
}
}

bool story::LayoutTool::busy() const {
    return preview_ && preview_->editing();
}

GameUiPreview* story::LayoutTool::preview() const {
    return preview_ && preview_->error().empty() ? preview_.get() : nullptr;
}

void story::LayoutTool::commit(const NodeEdit& ctx,const Json& document,bool reset) {
    auto& s=*preview_;
    if (!reset && (!s.gesture || s.gesture->original==s.gesture->draft)) {s.cancel();return;}
    const auto role=reset ? s.selected : s.gesture->role;
    auto params=Json{{"role",L::roles[role].name},
                     {"expected",reset ? L::current(document,role) : s.gesture->expected}};
    if (!reset) {
        auto rect=Json::array();
        for (const auto component : s.gesture->draft)
            rect.push_back(std::round(static_cast<double>(component)*1000000.)/1000000.);
        params["value"]=std::move(rect);
    }
    const auto result=ctx.session.edit("story.layout.edit",params);
    if (!result) {
        ctx.error=ctx.session.lastError();
        s.cancel();
        return;
    }
    ctx.error.clear();
    ctx.revision=0;
    s.gesture.reset();
    s.sync(narrative::sequence(ctx.session));
}

void story::LayoutTool::draw(const NodeEdit& ctx,const Json& document) {
    const auto& sequence=narrative::sequence(ctx.session);
    if (!sequence.graph() || !sequence.frame() || sequence.cursor().id.empty()) {
        preview_.reset();
        ImGui::TextDisabled("%s",layoutLabel("請選擇預覽節點。","Select a preview node."));
        return;
    }
    if (!preview_) preview_=std::make_shared<story::LayoutPreview>(sequence);
    auto& s=*preview_;
    s.sync(sequence);
    if (!s.error().empty()) {
        ui::statusText(s.error().c_str(),ui::StatusKind::Error);
        if (ui::button(layoutLabel("重新載入皮膚","Retry skin"))) s.retry();
        ctx.ui.observe("story.layout.retry");
        return;
    }
    if (s.editing() && ImGui::IsKeyPressed(ImGuiKey_Escape)) s.cancel();

    const char* names[]={layoutLabel("對話框","Dialogue"),layoutLabel("立繪區","Cast"),layoutLabel("選項框","Choices"),
                         layoutLabel("存檔按鈕","Save"),layoutLabel("讀檔按鈕","Load")};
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
        ctx.ui.observe(std::string("story.layout.select.")+L::roles[i].name);
    }
    ui::nextToolbarItem(110*ctx.ui.dpi);
    if (ImGui::Checkbox(layoutLabel("顯示邊框","Guides"),&s.guides)) s.cancel();
    ctx.ui.observe("story.layout.guides");
    ui::nextToolbarItem(100*ctx.ui.dpi);
    ImGui::Checkbox(layoutLabel("吸附對齊","Snap"),&s.snap);
    ctx.ui.observe("story.layout.snap");
    if (!s.choiceNode().empty()) {
        ui::nextToolbarItem(112*ctx.ui.dpi);
        bool show=s.choices();
        if (ImGui::Checkbox(layoutLabel("顯示選項","Show choices"),&show)) s.toggleChoices();
        ctx.ui.observe("story.layout.choices");
        if (s.choices() && s.choiceNode()!=s.node()) {
            ui::nextToolbarItem(150*ctx.ui.dpi);
            ImGui::TextDisabled(layoutLabel("選項取自 %s","Choices from %s"),s.choiceNode().c_str());
        }
    }

    const auto role=s.selected;
    const char* keys[]={layoutLabel("左","Left"),layoutLabel("上","Top"),layoutLabel("寬","Width"),layoutLabel("高","Height")};
    for (unsigned i=0; i<4; ++i) {
        if (i) ui::nextToolbarItem(143*ctx.ui.dpi);
        const auto current=s.box(role);
        float value=100*current[i];
        const auto limit=i<2 ? 1-current[i+2] : 1-current[i-2];
        ImGui::SetNextItemWidth(86*ctx.ui.dpi);
        const bool changed=ImGui::DragFloat(keys[i],&value,.1F,i<2 ? 0.F : .1F,100*limit,
                                            "%.2f %%",ImGuiSliderFlags_AlwaysClamp);
        ctx.ui.observe("story.layout.value."+std::to_string(i));
        if (ImGui::IsItemActivated()) s.begin(-1,{});
        if (changed && s.gesture && s.gesture->handle==-1) {
            auto next=current;
            next[i]=std::clamp(value/100.F,i<2 ? 0.F : .001F,std::max(i<2 ? 0.F : .001F,limit));
            s.adjust(next);
        }
        if (ImGui::IsItemDeactivated() && s.gesture && s.gesture->handle==-1) commit(ctx,document);
    }
    ui::nextToolbarItem(110*ctx.ui.dpi);
    if (ui::button(layoutLabel("水平居中","Center X"))) {
        auto next=s.box(role);
        s.begin(-1,{});
        next[0]=(1-next[2])*.5F;
        s.adjust(next);
        commit(ctx,document);
    }
    ctx.ui.observe("story.layout.center");
    ui::nextToolbarItem(135*ctx.ui.dpi);
    if (ui::button(layoutLabel("恢復皮膚預設值","Clear override"),{ui::ButtonVariant::Default,false,!s.layout().authored[role]}))
        commit(ctx,document,true);
    ctx.ui.observe("story.layout.reset");
    ui::nextToolbarItem(220*ctx.ui.dpi);
    ImGui::TextColored(ui::ThemeTokens::dark().accent,"%s   /   %s",names[role],
                       role==L::Actors ? layoutLabel("場景畫布","Stage canvas") : s.layout().targets[role].c_str());
    const auto factor=[&](const char* caption,const char* field,double original,float low,float high) {
        ui::nextToolbarItem(192*ctx.ui.dpi);
        ImGui::SetNextItemWidth(104*ctx.ui.dpi);
        float value=static_cast<float>(s.style && s.style->field==field ? s.style->draft : original);
        const bool changed=ImGui::DragFloat(caption,&value,.01F,low,high,"%.2f",ImGuiSliderFlags_AlwaysClamp);
        ctx.ui.observe(std::string("story.layout.")+field);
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
        const auto result=ctx.session.edit("story.layout.style",
            {{"field",field},{"expected",change.original},{"value",change.draft}});
        if (!result) ctx.error=ctx.session.lastError();
        else { ctx.revision=0; ctx.error.clear(); s.sync(sequence); }
    };
    factor(layoutLabel("正文字號倍率","Text scale"),"fontScale",s.layout().fontScale,.25F,4.F);
    factor(layoutLabel("底色不透明度","Panel alpha"),"panelOpacity",s.layout().panelOpacity,0.F,1.F);
    ImGui::TextDisabled("%s",layoutLabel("拖動區域或邊框手柄。松開寫入樣式，Esc 取消，Alt 暫停吸附。每次操作可獨立復原。",
                                    "Drag a box or a handle. Release to save, Esc to cancel, Alt to bypass snapping. One undo per gesture."));
    if (s.editing()) ImGui::TextDisabled("%s",layoutLabel("正在預覽，尚未寫入檔案。","Preview in progress. No file written."));
    else ImGui::TextDisabled("%s   /   %s",document.at("skin").at("ui").get_ref<const std::string&>().c_str(),
                             names[role]);
}
} // namespace azurerender
#else
namespace azurerender {
GameUiPreview* story::LayoutTool::preview() const {return nullptr;}
bool story::LayoutTool::busy() const {return false;}
}
#endif
