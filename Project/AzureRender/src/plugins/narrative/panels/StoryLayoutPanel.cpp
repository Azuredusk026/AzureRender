#include "StoryCanvasTools.hpp"
#include "StoryControls.hpp"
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
        if (ui::button(label("Reload Skin","重新載入外觀"))) s.retry();
        ctx.ui.observe("story.layout.retry");
        hint(label("Try loading the layout skin again.","重新讀取介面外觀。"));
        return;
    }
    if (s.editing() && ImGui::IsKeyPressed(ImGuiKey_Escape)) s.cancel();

    const char* names[]={layoutLabel("對話框","Dialogue"),layoutLabel("立繪區","Cast"),layoutLabel("選項框","Choices"),
                         layoutLabel("存檔按鈕","Save"),layoutLabel("讀檔按鈕","Load")};
    PropertyTable fields("story.layout.properties");
    fields.row(label("Element","元件"),[&] {
        if (ImGui::BeginCombo("##element",names[s.selected])) {
            for (unsigned i=0; i<L::Count; ++i) {
                const bool disabled=(i==L::Actors && document.at("cast").empty()) ||
                                    (i==L::Choices && s.choiceNode().empty());
                if (ImGui::Selectable(names[i],s.selected==i,disabled ? ImGuiSelectableFlags_Disabled : 0)) {
                    s.cancel();
                    s.selected=static_cast<L::Role>(i);
                    if (i==L::Choices && !s.choices()) s.toggleChoices();
                }
                ctx.ui.observe(std::string("story.layout.select.")+L::roles[i].name);
                if (disabled) hint(i==L::Actors ? label("Add a cast member first.","請先建立角色。") :
                                                label("Add a choice first.","請先建立選項。"));
            }
            ImGui::EndCombo();
        }
        ctx.ui.observe("story.layout.element");
        hint(label("Choose which part of the interface to position.","選擇要調整位置的介面元件。"));
    });
    fields.row(label("Guides","顯示邊框"),[&] {
        if (ImGui::Checkbox("##guides",&s.guides)) s.cancel();
        ctx.ui.observe("story.layout.guides");
        hint(label("Show bounds and handles in the scene.","在場景中顯示邊框與控制點。"));
    });
    fields.row(label("Snap","吸附對齊"),[&] {
        ImGui::Checkbox("##snap",&s.snap);
        ctx.ui.observe("story.layout.snap");
        hint(label("Align to nearby guides. Hold Alt to bypass.","吸附到鄰近參考線。按住 Alt 可暫停吸附。"));
    });
    if (!s.choiceNode().empty()) fields.row(label("Show Choices","顯示選項"),[&] {
        bool show=s.choices();
        if (ImGui::Checkbox("##choices",&show)) s.toggleChoices();
        ctx.ui.observe("story.layout.choices");
        hint(label("Include choices in the layout preview.","在配置預覽中顯示選項。"));
        if (s.choices() && s.choiceNode()!=s.node()) {
            ImGui::SameLine();
            ImGui::TextDisabled(label("From %s","來自 %s"),s.choiceNode().c_str());
        }
    });

    const auto role=s.selected;
    const char* keys[]={layoutLabel("左","Left"),layoutLabel("上","Top"),layoutLabel("寬","Width"),layoutLabel("高","Height")};
    for (unsigned i=0; i<4; ++i) fields.row(keys[i],[&] {
        const auto current=s.box(role);
        float value=100*current[i];
        const auto limit=i<2 ? 1-current[i+2] : 1-current[i-2];
        const bool changed=ImGui::DragFloat("##placement",&value,.1F,i<2 ? 0.F : .1F,100*limit,
                                            "%.2f %%",ImGuiSliderFlags_AlwaysClamp);
        ctx.ui.observe("story.layout.value."+std::to_string(i));
        if (ImGui::IsItemActivated()) s.begin(-1,{});
        if (changed && s.gesture && s.gesture->handle==-1) {
            auto next=current;
            next[i]=std::clamp(value/100.F,i<2 ? 0.F : .001F,std::max(i<2 ? 0.F : .001F,limit));
            s.adjust(next);
        }
        if (ImGui::IsItemDeactivated() && s.gesture && s.gesture->handle==-1) commit(ctx,document);
    });
    fields.row(label("Position","位置"),[&] {
        if (ui::button(label("Center","水平置中"),{ui::ButtonVariant::Default,false,false,
                        label("Center this element horizontally.","將此元件水平置中。")})) {
            auto next=s.box(role);
            s.begin(-1,{});
            next[0]=(1-next[2])*.5F;
            s.adjust(next);
            commit(ctx,document);
        }
        ctx.ui.observe("story.layout.center");
        ImGui::SameLine();
        if (ui::button(label("Reset","還原"),{ui::ButtonVariant::Default,false,!s.layout().authored[role],
                        label("Restore the position and size defined by the skin.","還原外觀設定中的位置與大小。")}))
            commit(ctx,document,true);
        ctx.ui.observe("story.layout.reset");
    });
    const auto factor=[&](const char* caption,const char* field,double original,float low,float high) {
        fields.row(caption,[&] {
            float value=static_cast<float>(s.style && s.style->field==field ? s.style->draft : original);
            const bool changed=ImGui::DragFloat("##style",&value,.01F,low,high,"%.2f",ImGuiSliderFlags_AlwaysClamp);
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
        });
    };
    factor(layoutLabel("正文字號倍率","Text scale"),"fontScale",s.layout().fontScale,.25F,4.F);
    factor(layoutLabel("底色不透明度","Panel Opacity"),"panelOpacity",s.layout().panelOpacity,0.F,1.F);
    fields.row(label("Target","目標"),[&] {
        ImGui::TextWrapped("%s",role==L::Actors ? label("Stage canvas","場景畫布") : s.layout().targets[role].c_str());
        hint(document.at("skin").at("ui").get_ref<const std::string&>().c_str());
        ImGui::TextWrapped("%s",s.editing() ?
            label("Release to apply. Press Esc to cancel.","鬆開即可套用。按 Esc 取消。") :
            label("Drag the box or its handles in the scene.","在場景中拖曳邊框或控制點。"));
    });
}
} // namespace azurerender
#else
namespace azurerender {
GameUiPreview* story::LayoutTool::preview() const {return nullptr;}
bool story::LayoutTool::busy() const {return false;}
}
#endif
