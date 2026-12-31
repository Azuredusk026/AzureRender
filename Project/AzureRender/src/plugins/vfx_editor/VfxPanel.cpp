#include "EmitterPreview.hpp"
#include "LifetimeCurve.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPlugins.hpp"
#include "ui/Containers.hpp"
#include "ui/Widgets.hpp"

namespace azurerender::vfx_editor {
namespace {
using Style = ui::ButtonVariant;

class Panel final : public IEditorPanel {
public:
    explicit Panel(EditorSession& session) : session_(session) {}
    std::string_view id() const noexcept override { return "vfx-editor"; }
    std::string_view title() const noexcept override { return "VFX Editor"; }

    void draw(PanelContext& context) override {
        const auto& view = context.ui();
        const auto& modes=session_.plugins().previewModes();
        if (firstDraw_ && modes.sources().size()>1) {
            // Keep the scene visible while comparing providers. Users can
            // still dock this panel after the initial placement.
            const auto* vp=ImGui::GetMainViewport();
            const auto w=std::min(440*view.dpi,vp->WorkSize.x*.48F);
            const auto h=std::min(700*view.dpi,vp->WorkSize.y*.78F);
            ImGui::SetNextWindowDockID(0,ImGuiCond_Appearing);
            ImGui::SetNextWindowPos({vp->WorkPos.x+vp->WorkSize.x-w-14*view.dpi,
                                     vp->WorkPos.y+(vp->WorkSize.y-h)*.5F},ImGuiCond_Appearing);
            ImGui::SetNextWindowSize({w,h},ImGuiCond_Appearing);
        } else ImGui::SetNextWindowSize({400*view.dpi,590*view.dpi},ImGuiCond_FirstUseEver);
        firstDraw_=false;
        ui::WindowScope window("VFX Editor###vfx-editor",session_.workspace().open("vfx-editor"));
        if (!window) return;
        ImGui::BeginDisabled(session_.playing() || session_.building());
        if (modes.sources().size()>1) {
            ImGui::TextUnformatted("场景预览");
            for (const auto& row : session_.plugins().packageReport().at("packages")) {
                const auto& id=row.at("id").get_ref<const std::string&>();
                if (!modes.sources().count(id)) continue;
                if (ImGui::GetContentRegionAvail().x>180*view.dpi) ImGui::SameLine();
                if (ImGui::RadioButton(row.at("chinese").get_ref<const std::string&>().c_str(),
                                       modes.active()==id))
                    run("preview.mode",{{"id",id}});
                view.observe("preview.mode."+id);
            }
            ImGui::Separator();
        }
        const bool wide = ImGui::GetContentRegionAvail().x>=1040*view.dpi &&
            ImGui::BeginTable("vfx-dock",2,ImGuiTableFlags_BordersInnerV);
        if (wide) {
            ImGui::TableSetupColumn("时钟",ImGuiTableColumnFlags_WidthFixed,248*view.dpi);
            ImGui::TableSetupColumn("参数",ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableNextColumn();
        }
        try { controls(view,wide); }
        catch (const std::exception& ex) { error_ = ex.what(); }
        if (wide) ImGui::EndTable();
        ImGui::EndDisabled();
        if (!error_.empty()) ui::resultMessage(error_,true);
    }

private:
    EditorSession& session_;
    bool firstDraw_=true;
    CurveEditor curve_, layout_;
    std::string selection_, asset_, error_;
    bool run(const std::string& command, Json args=Json::object(), const std::string& merge={}) {
        auto result = session_.edit(command,std::move(args),merge);
        if (result) error_.clear();
        else error_ = result.diagnostics.empty() ? "操作失败" : result.diagnostics.front().value("message","操作失败");
        return bool(result);
    }

    void controls(const EditorPanelUi& view,bool wide) {
        const auto& c = session_.context();
        const auto* node = c.selectedNode();
        auto& preview = session_.documentService<Preview>();
        const auto button = [&](const char* label,const std::string& name,Style style=Style::Default,bool disabled=false) {
            const bool pressed = ui::button(label,{style,false,disabled});
            view.observe("vfx."+name);
            return pressed;
        };
        if (button("新建发射器","create",Style::Primary)) {
            if (run("vfx.create")) run("vfx.preview",{{"action","play"}});
            return;
        }
        ImGui::SameLine();
        if (button("撤销","undo",Style::Default,!c.canUndo())) { run("history.undo"); return; }
        ImGui::SameLine();
        if (button("重做","redo",Style::Default,!c.canRedo())) { run("history.redo"); return; }
        ImGui::SameLine();
        if (button(c.dirty()?"保存 *":"保存","save")) { run("document.save"); return; }
        ImGui::SetNextItemWidth(-1);
        if (ImGui::BeginCombo("##emitters",emitter(node) ? node->id.c_str() : "选择场景发射器")) {
            std::string target;
            for (const auto& n : c.scene().nodes)
                if (emitter(&n) && ImGui::Selectable(n.id.c_str(),&n==node)) target=n.id;
            ImGui::EndCombo();
            if (!target.empty()) { run("node.select",{{"id",target}}); return; }
        }
        if (!emitter(node) || c.selectedNodes().size()!=1) {
            ImGui::TextWrapped("新建刚性粒子池，或选中已有粒子模型。");
            if (node && !node->resourceId.empty() && !emitter(node) && button("挂到已有粒子池","attach"))
                run("vfx.attach",{{"node",node->id}});
            return;
        }
        const auto selected = c.documentId()+"/"+node->id;
        if (selection_!=selected) {
            selection_=selected;
            asset_.clear();
            error_.clear();
        }
        const auto& info = preview.cache.inspect(c,*node);
        if (asset_!=node->resourceId) {
            asset_=node->resourceId;
            if (info.recipe) {
                curve_.draft = layout_.draft = *info.recipe;
                layout_.texture = info.recipe->texture;
            }
        }
        const std::string owner = node->id;
        const auto e = *emitter(node);
        const bool selectedMode=session_.plugins().previewModes().active()=="vfx-editor";
        {
            const bool playing = selectedMode && preview.running() && preview.active();
            for (const auto& action : {std::pair{playing?"暂停":"播放",playing?"pause":"play"},
                 {"单步","step"},{"重置","reset"},{"跟随场景","release"}}) {
                if (button(action.first,action.second,Style::Toolbar)) run("vfx.preview",{{"action",action.second}});
                ImGui::SameLine();
            }
            ImGui::NewLine();
            float time = float(preview.seconds());
            ImGui::SetNextItemWidth(-1);
            if (ImGui::SliderFloat("##time",&time,0,std::max(2.F,e.lifetime+e.delay),"%.3f s"))
                run("vfx.preview",{{"action","seek"},{"seconds",time}});
            view.observe("vfx.seek");
        }
        ImGui::TextDisabled("%u 槽  /  %d 帧  /  %s",unsigned(info.roots/e.atlasFrames),e.atlasFrames,
                            !selectedMode?"时钟已挂起":preview.active()?"独立时钟":"场景时钟");
        if (wide) ImGui::TableNextColumn();
        if (!ImGui::BeginTabBar("##vfx")) return;
        ImGui::PushItemWidth(-91*view.dpi);
        const auto tab = [&](const char* title,const char* name) {
            const bool active = ImGui::BeginTabItem(title);
            view.observe(std::string("vfx.tab.")+name);
            return active;
        };
        if (tab("发射","source")) {
            source(view,e,owner,wide);
            ImGui::EndTabItem();
        }
        if (tab("寿命曲线","curve")) {
            const bool row = wide && ImGui::BeginTable("curve-tools",3,ImGuiTableFlags_BordersInnerV);
            if (row) ImGui::TableNextColumn();
            if (info.recipe && node->instanceOf.empty()) {
                if (curve_.draw(view,row)) apply(curve_.draft,owner);
            } else ImGui::TextWrapped("原模型保留材质颜色。新建粒子池可编辑 RGBA 关键帧。");
            if (row) ImGui::TableNextColumn();
            scalar(view,owner,"grow","渐大",e.grow,0,1);
            scalar(view,owner,"shrink","缩小",e.shrink,0,1);
            scalar(view,owner,"fadeIn","淡入",e.fadeIn,0,1);
            scalar(view,owner,"fadeOut","淡出",e.fadeOut,0,1);
            if (row) ImGui::EndTable();
            ImGui::EndTabItem();
        }
        if (tab("粒子池","pool")) {
            const bool row = wide && ImGui::BeginTable("pool-tools",3,ImGuiTableFlags_BordersInnerV);
            if (row) ImGui::TableNextColumn();
            if (info.recipe && node->instanceOf.empty()) {
                if (layout_.layout(view,row)) apply(layout_.draft,owner);
            } else {
                int frames=e.atlasFrames;
                if (ImGui::InputInt("每槽帧数",&frames)) change(owner,"atlasFrames",frames);
            }
            scalar(view,owner,"atlasCycles","图集周期",e.atlasCycles,.001F,256);
            if (row) ImGui::EndTable();
            ImGui::EndTabItem();
        }
        if (tab("时钟与爆发","timing")) {
            timing(view,e,owner,wide);
            ImGui::EndTabItem();
        }
        ImGui::PopItemWidth();
        ImGui::EndTabBar();
    }

    void apply(const Pool& pool, const std::string& owner) {
        if (!run("vfx.pool",{{"node",owner},{"resource",asset_},{"pool",pool.encode()}})) asset_.clear();
    }
    void change(const std::string& owner,const std::string& field,Json value,bool merge=false) {
        run("vfx.patch",{{"node",owner},{"fields",{{field,std::move(value)}}}},
            merge ? "vfx."+owner+"."+field : "");
    }
    void scalar(const EditorPanelUi& view, const std::string& owner,const char* field,const char* label,
                float value,float lo,float hi,float step=.01F) {
        if (ImGui::DragFloat(label,&value,step,lo,hi,"%.3f",ImGuiSliderFlags_AlwaysClamp))
            change(owner,field,value,true);
        view.observe(std::string("vfx.")+field);
        if (ImGui::IsItemDeactivatedAfterEdit()) session_.edits().endContinuousEdit();
    }
    void source(const EditorPanelUi& view, Emitter e, const std::string& owner, bool wide) {
        const bool row = wide && ImGui::BeginTable("source-tools",4,ImGuiTableFlags_BordersInnerV);
        if (row) ImGui::TableNextColumn();
        const auto flag = [&](const char* field,const char* label,bool value) {
            if (ImGui::Checkbox(label,&value)) change(owner,field,value);
            view.observe(std::string("vfx.")+field);
        };
        const auto vector = [&](const char* field,const char* label,Emitter::Vec3 value,float lo,float hi) {
            if (ImGui::DragFloat3(label,value.data(),.02F,lo,hi,"%.2f",ImGuiSliderFlags_AlwaysClamp))
                change(owner,field,value,true);
            view.observe(std::string("vfx.")+field);
            if (ImGui::IsItemDeactivatedAfterEdit()) session_.edits().endContinuousEdit();
        };
        flag("enabled","启用",e.enabled);
        ImGui::SameLine();
        flag("prewarm","预热",e.prewarm);
        ImGui::SameLine();
        flag("worldAcceleration","世界重力",e.worldAcceleration);
        const bool sphere = internal::vectorLength(e.direction)<1e-6F;
        if (ImGui::RadioButton("盒体",!sphere)) change(owner,"direction",{0,1,0});
        view.observe("vfx.box");
        ImGui::SameLine();
        if (ImGui::RadioButton("球形",sphere)) change(owner,"direction",{0,0,0});
        view.observe("vfx.sphere");
        ImGui::SameLine();
        bool billboard = e.billboard;
        if (ImGui::Checkbox("面向相机",&billboard)) run("vfx.patch",{{"node",owner},
            {"fields",{{"billboard",billboard},{"upright",false},{"alignDirection",false}}}});
        view.observe("vfx.billboard");
        scalar(view,owner,"rate","每秒发射",e.rate,0,4096,.25F);
        scalar(view,owner,"lifetime","寿命 (s)",e.lifetime,std::max(.001F,e.lifetimeMin),3600);
        if (row) ImGui::TableNextColumn();
        vector("origin","中心",e.origin,-10000,10000);
        vector("extent","范围",e.extent,0,10000);
        if (!sphere) vector("direction","方向",e.direction,-1,1);
        vector("velocity","速度",e.velocity,-1000,1000);
        if (row) ImGui::TableNextColumn();
        vector("acceleration","重力",e.acceleration,-1000,1000);
        scalar(view,owner,"speedMin","最低初速",e.speedMin,0,e.speedMax);
        scalar(view,owner,"speedMax","最高初速",e.speedMax,e.speedMin,1000);
        scalar(view,owner,"spread","扩散",e.spread,0,1);
        if (row) ImGui::TableNextColumn();
        scalar(view,owner,"sizeMin","最小尺寸",e.sizeMin,.0001F,e.sizeMax,.002F);
        scalar(view,owner,"sizeMax","最大尺寸",e.sizeMax,e.sizeMin,10000,.002F);
        scalar(view,owner,"lifetimeMin","最短寿命",e.lifetimeMin,0,e.lifetime);
        if (e.billboard) flag("upright","保持竖直",e.upright);
        else flag("alignDirection","对齐方向",e.alignDirection);
        if (row) ImGui::EndTable();
    }
    void timing(const EditorPanelUi& view, Emitter e, const std::string& owner, bool wide) {
        const bool row = wide && ImGui::BeginTable("timing-tools",3,ImGuiTableFlags_BordersInnerV);
        if (row) ImGui::TableNextColumn();
        scalar(view,owner,"speed","倍率",e.speed,0,16);
        scalar(view,owner,"delay","延时 (s)",e.delay,0,86400);
        if (ImGui::InputInt("随机种子",&e.seed)) change(owner,"seed",e.seed);
        if (row) ImGui::TableNextColumn();
        scalar(view,owner,"drag","阻力",e.drag,0,100);
        scalar(view,owner,"spin","自转",e.spin,-100,100);
        scalar(view,owner,"noise","扰动",e.noise,0,100);
        scalar(view,owner,"orbit","环绕",e.orbit,-100,100);
        if (row) ImGui::TableNextColumn();
        if (!e.rate) {
            if (ImGui::InputInt("每组数量",&e.count)) change(owner,"count",e.count);
            if (ImGui::InputInt("轮数",&e.cycles)) change(owner,"cycles",e.cycles);
            scalar(view,owner,"interval","间隔",e.interval,.001F,86400);
            scalar(view,owner,"period","周期",e.period,0,86400);
        } else ImGui::TextDisabled("每秒发射为 0 时启用爆发。");
        if (row) ImGui::EndTable();
    }
};
}

std::unique_ptr<IEditorPanel> makePanel(EditorSession& session) { return std::make_unique<Panel>(session); }
}
