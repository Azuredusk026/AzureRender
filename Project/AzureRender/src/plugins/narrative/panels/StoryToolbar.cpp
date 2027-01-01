#include "NarrativeWorkspace.hpp"
#include "StoryControls.hpp"
#include "StoryGraphView.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPluginUi.hpp"
#include "plugins/narrative/NarrativeDocument.hpp"
#include "plugins/narrative/authoring/StorySourceSession.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace azurerender {
namespace {
using story::label;
using story::menuItem;
using story::Tool;

struct View {
    const char* key;
    const char* title;
    const char* help;
    float width() const { return std::max(ImGui::GetFrameHeight(),ui::buttonWidth(title)); }
};

void drawViews(const story::NodeEdit& edit,const std::vector<View>& views,int& selected) {
    std::vector<const char*> labels;
    for (const auto& view : views) labels.push_back(view.title);
    ui::segmentedControl("views",labels,selected);
    // The shared widget exposes its enclosing group. Each segment has zero
    // spacing, a frame-height minimum and two horizontal padding insets.
    auto p=ImGui::GetItemRectMin();
    const float height=ImGui::GetFrameHeight();
    for (const auto& view : views) {
        const float width=view.width();
        if (edit.ui.observeRect) edit.ui.observeRect(view.key,{p.x,p.y,width,height});
        if (ImGui::IsItemHovered() && ImGui::IsMouseHoveringRect(p,{p.x+width,p.y+height}))
            ImGui::SetTooltip("%s",view.help);
        p.x+=width;
    }
}

void storyData(const story::NodeEdit& edit,const nlohmann::json& doc,const nlohmann::json& line,
               bool standalone,bool layered,Tool& action) {
    ImGui::SeparatorText(label("Story Data","故事資料"));
    const bool choices=!line.contains("command") && (standalone || !line.value("ending",false)) &&
                       doc.value("choiceSlots",512u)>0;
    if (menuItem(edit,"story.choice.open",label("Choices","選項"),choices ?
        label("Edit choices, conditions and branch order.","編輯選項、條件與分支順序。") :
        label("Choose a dialogue line with available branches.","請選取可建立分支的對話節點。"),choices))
        action=Tool::Choices;
    if (menuItem(edit,"story.variable.open",label("Variables","變數"),
        label("Edit initial values, references and assignments.","編輯初始值、參照與賦值。")))
        action=Tool::Variables;
    const bool cast=layered && doc.contains("cast") && !doc.at("cast").empty();
    if (menuItem(edit,"story.cast.open",label("Cast","角色"),cast ?
        label("Edit characters, expressions and staging.","編輯角色、表情與出場配置。") :
        label("Open a layered story with a cast to edit characters.","請開啟含角色的分層故事。"),cast))
        action=Tool::Cast;
}

void storyTools(const story::NodeEdit& edit,const nlohmann::json& snapshot,bool standalone,Tool& action) {
    ImGui::SeparatorText(label("Tools","工具"));
    if (menuItem(edit,"story.check",label("Validate Story","驗證故事"),standalone ?
        label("Check the current story and its connections.","檢查目前的故事與連線。") :
        label("Check the files on disk and keep the current preview.","檢查磁碟檔案並保留目前預覽。")))
        action=Tool::Validate;
    const auto* needsProject=label("Requires a project language table.","需要專案的語言資料表。");
    if (menuItem(edit,"story.locale.export",label("Export Strings","匯出字串"),standalone ? needsProject :
        label("Export original text to Translations. The Console shows the path.","將原文匯出至 Translations。在主控台查看路徑。"),
        !standalone)) action=Tool::Export;
    if (menuItem(edit,"story.locale.kit",label("Translation Kit","翻譯套件"),standalone ? needsProject :
        label("Export chapters for a language and identify missing translations.","按語言匯出章節並列出待譯項目。"),
        !standalone)) action=Tool::Translation;
    if (standalone) return;
    const auto& modules=snapshot.at("modules");
    if (modules.empty()) {
        if (menuItem(edit,"story.source.split",label("Split Chapters","分割章節"),
            label("Create a separate file for each chapter. Undo rejoins them.","每章建立一個檔案。復原可合併故事。")))
            action=Tool::Split;
    } else {
        ImGui::TextDisabled(label("Chapter files: %zu","章節檔案數量：%zu"),modules.size());
        if (ImGui::IsItemHovered()) {
            ImGui::BeginTooltip();
            for (const auto& path : modules) ImGui::TextUnformatted(path.get_ref<const std::string&>().c_str());
            ImGui::EndTooltip();
        }
    }
}
} // namespace

void NarrativeWorkspace::setStoryMode(StoryMode mode) {
    if (storyMode_==mode) return;
    storyTimeline_.stop();
    storyTimeline_={};
    hotspots_={};
    layout_={};
    pose_={};
    // The primary graph follows the host tab layout. Stage tools also need the scene.
    arrangeStage_=true;
    if (mode!=StoryMode::Writing && narrative::source(*session_).asset().empty())
        session_->workspace().setVisible("viewport",true);
    storyMode_=mode;
    if (mode==StoryMode::Explore || mode==StoryMode::Layout) expanded_=false;
    storyError_.clear();
}

story::Tool NarrativeWorkspace::drawStoryToolbar(const story::NodeEdit& edit,const nlohmann::json& line,
                                                 bool idle,bool layered,bool compact) {
    if (!ui::beginToolbarStrip("story.tools")) {
        ui::endToolbarStrip();
        return Tool::None;
    }
    const auto& doc=storySnapshot_.at("document");
    const auto& source=narrative::source(*session_);
    const bool standalone=storyGraph_->standalone();
    const bool writing=storyMode_==StoryMode::Writing;
    const float dpi=edit.ui.dpi;
    const float gap=4*dpi;
    const float height=ImGui::GetFrameHeight();
    const float available=ImGui::GetContentRegionAvail().x;
    const float moreX=ImGui::GetCursorPosX()+available-1.2F*height;
    const auto* busy=label("Stop the preview or finish the current edit first.","請先停止預覽或完成目前的編輯。");
    const auto* play=label("Play","播放");
    const auto* playHelp=label("Play the story from its entry node.","從起始節點播放故事。");
    const auto* fit=label("Fit","顯示全部");
    const auto* fitHelp=label("Frame all nodes on this page (F).","顯示本頁所有節點（F）。");
    const auto* search=label("Search nodes...","搜尋節點…");
    const auto* searchHelp=label("Find a node by name, speaker or dialogue.","依名稱、說話者或對話搜尋節點。");
    std::vector<View> views{
        {"story.mode.writing",label("Graph","節點圖"),label("Edit nodes and connections.","編輯節點與連線。")},
        {"story.mode.timeline",label("Timeline","時間軸"),label("Preview timing and edit keyframes for the selected line.","預覽目前對話的時間並編輯關鍵影格。")}
    };
    if (layered) {
        views.push_back({"story.mode.explore",label("Explore","探索"),label("Place interactive hotspots on the stage.","在舞台上配置互動熱點。")});
        views.push_back({"story.mode.layout",label("UI Layout","介面配置"),label("Position dialogue, choices and controls.","配置對話、選項與按鈕。")});
    }

    auto action=Tool::None;
    int mode=static_cast<int>(storyMode_);
    const auto playCurrent=[&] {
        if (menuItem(edit,"story.play-current",label("Play From Here","從這裡播放"),
            label("Start at the selected node and preview time.","從所選節點與目前預覽時間開始播放。")))
            action=Tool::PlayCurrent;
    };
    const auto findNode=[&](float width) {
        if (ui::searchField("##node-search",search,storyGraphSearch_,width)) action=Tool::Search;
        edit.ui.observe("story.graph.search");
        story::hint(searchHelp);
    };
    const auto start=ImGui::GetCursorPosX();
    bool showViews=false,showPlay=false,showSearch=false,showFit=false;
    {
        ui::ScopedStyle style;
        style.variable(ImGuiStyleVar_ItemSpacing,{gap,ImGui::GetStyle().ItemSpacing.y})
             .variable(ImGuiStyleVar_FramePadding,{5*dpi,ImGui::GetStyle().FramePadding.y});
        const auto viewWidth=std::accumulate(views.begin(),views.end(),0.F,
            [](float total,const View& view){return total+view.width();});
        const float playButton=std::max(ui::buttonWidth(play),46*dpi);
        const float playWidth=playButton+20*dpi+1;
        showPlay=moreX-start>=playWidth+gap;
        showViews=moreX-start>=viewWidth+playWidth+3*gap+1;
        if (showViews) {
            drawViews(edit,views,mode);
            ui::toolbarSeparator();
        }
        if (showPlay) {
            ui::ScopedDisabled disabled(!idle,busy);
            if (ui::button(play,{ui::ButtonVariant::Primary,false,false,playHelp,{playButton,0}})) action=Tool::Play;
            edit.ui.observe("story.play-story");
            ImGui::SameLine(0,1);
            if (ui::button("##play-options",{ui::ButtonVariant::Default,false,false,
                           label("Choose where to start playback.","選擇播放起點。"),{20*dpi,height}}))
                ImGui::OpenPopup("##play-menu");
            story::dropdownIndicator("##play-menu",dpi,2*height,playButton+1);
            edit.ui.observe("story.play-options");
            if (ImGui::BeginPopup("##play-menu")) {
                playCurrent();
                ImGui::EndPopup();
            }
            ImGui::SameLine();
        }
        const float room=moreX-ImGui::GetCursorPosX()-gap;
        const float fitWidth=ui::buttonWidth(fit);
        showFit=room>=fitWidth+gap+56*dpi;
        const float searchWidth=room-(showFit ? fitWidth+gap : 0.F);
        showSearch=searchWidth>=56*dpi;
        if (showSearch) {
            findNode(std::min(searchWidth,215*dpi));
            ImGui::SameLine();
        }
        if (showFit) {
            if (ui::button(fit,{ui::ButtonVariant::Toolbar,false,false,fitHelp})) action=Tool::Fit;
            edit.ui.observe("story.graph.fit");
            ImGui::SameLine();
        }
    }
    ImGui::SetCursorPosX(std::max(start,moreX));
    ui::toolbarOverflowMenu("story.more",[&] {
        if (!showViews) {
            ImGui::SeparatorText(label("View","檢視"));
            for (int i=0;i<static_cast<int>(views.size());++i) {
                const auto& view=views[i];
                if (menuItem(edit,view.key,view.title,view.help,true,mode==i)) mode=i;
            }
        }
        if (!showSearch) findNode(180*dpi);
        if (!showFit && menuItem(edit,"story.graph.fit",fit,fitHelp)) action=Tool::Fit;
        {
            ui::ScopedDisabled disabled(!idle,busy);
            if (!showPlay) {
                if (menuItem(edit,"story.play-story",play,playHelp)) action=Tool::Play;
                playCurrent();
            }
            storyData(edit,doc,line,standalone,layered,action);
            storyTools(edit,storySnapshot_,standalone,action);
            assets_.menu(edit,action);
            if (storySnapshot_.value("pendingRoutes",false) &&
                menuItem(edit,"story.graph.discard",label("Discard Draft","放棄草稿"),
                    label("Restore the story before the unfinished connections.","還原至開始編輯未完成連線前的故事。")))
                action=Tool::Discard;
        }
        ImGui::SeparatorText(label("View & Sync","檢視與同步"));
        if (writing && compact &&
            menuItem(edit,"story.node.inspector",label("Node Inspector…","節點屬性…"),
                     label("Edit the selected node in a separate window.","在獨立視窗編輯所選節點。"),idle))
            action=Tool::Inspector;
        if (menuItem(edit,"story.graph.focus",label("Focus Node","聚焦節點"),
                     label("Center the graph on the selected node.","將所選節點置於畫布中央。")))
            action=Tool::Focus;
        if (doc.at("nodes").size()>story::GraphView::pageSize &&
            menuItem(edit,"story.graph.pin",pinnedNode_.empty() ? label("Pin Node","固定節點") : label("Unpin Node","取消固定節點"),
                     label("Keep the selected node visible across pages.","跨頁連線時保持所選節點可見。"),true,!pinnedNode_.empty()))
            action=Tool::Pin;
        {
            ui::ScopedDisabled disabled(!idle,busy);
            if (menuItem(edit,"story.source.watch",label("Auto Reload","自動重新載入"),
                    label("Watch story files and keep the last valid preview on errors.","監看故事檔案。發生錯誤時保留上次有效的預覽。"),
                    true,source.watching())) action=Tool::Watch;
            if (menuItem(edit,"story.source.reload",label("Refresh","重新整理"),
                    label("Reload the story, command definitions and stage from disk.","從磁碟重新載入故事、指令定義與舞台。")))
                action=Tool::Refresh;
        }
        if ((writing || storyMode_==StoryMode::Timeline) &&
            menuItem(edit,"story.workspace.expand",expanded_ ? label("Dock","停靠") : label("Expand","展開"),
                expanded_ ? label("Return to the docked panel.","返回停靠面板。") :
                            label("Use the full workspace for this story.","以完整工作區編輯故事。")))
            action=Tool::Expand;

        // Keep tall menus on screen after their contents have been measured.
        const auto* popupWork = ImGui::GetWindowViewport();
        const auto popupPos = ImGui::GetWindowPos();
        const float limitY = popupWork->WorkPos.y + std::max(0.F, popupWork->WorkSize.y - ImGui::GetWindowHeight());
        const float popupY = std::clamp(popupPos.y, popupWork->WorkPos.y, limitY);
        if (popupY != popupPos.y) ImGui::SetWindowPos({popupPos.x, popupY});
    },label("More story options","更多故事選項"));
    edit.ui.observe("story.overflow");
    ui::endToolbarStrip();
    edit.ui.observe("story.toolbar");
    setStoryMode(static_cast<StoryMode>(mode));
    return action;
}
} // namespace azurerender
