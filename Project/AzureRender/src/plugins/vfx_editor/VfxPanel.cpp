#include "EmitterPreview.hpp"
#include "LifetimeCurve.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPlugins.hpp"
#include "ui/Containers.hpp"
#include "ui/Widgets.hpp"
#include "ui/localization/Localization.hpp"
#include <imgui_internal.h>
#include <algorithm>
#include <cmath>

namespace azurerender::vfx_editor {
namespace {
using Style = ui::ButtonVariant;

class Panel final : public IEditorPanel {
public:
    explicit Panel(EditorSession& session) : session_(session) {}
    std::string_view id() const noexcept override { return "vfx-editor"; }
    std::string_view title() const noexcept override { return "Particle System"; }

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
        } else {
            ImGui::SetNextWindowSize({440*view.dpi,680*view.dpi},ImGuiCond_FirstUseEver);
            if (firstDraw_) dockBesideScene(view.dpi);
        }
        firstDraw_=false;
        const auto label = std::string(ui::tr("Particle System")) + "###vfx-editor";
        ui::WindowScope window(label.c_str(),session_.workspace().open("vfx-editor"));
        if (!window) return;
        const bool busy = session_.playing() || session_.building() || session_.context().importing() ||
                          session_.dropImporting() || session_.reimporting();
        ImGui::BeginDisabled(busy);
        if (modes.sources().size()>1) {
            ImGui::TextUnformatted(ui::tr("Scene Preview"));
            for (const auto& row : session_.plugins().packageReport().at("packages")) {
                const auto& id=row.at("id").get_ref<const std::string&>();
                if (!modes.sources().count(id)) continue;
                const auto* name = ui::tr(id == "vfx-editor" ? "Particle System" :
                    row.at("english").get_ref<const std::string&>().c_str());
                ui::nextToolbarItem(ui::buttonWidth(name) + ImGui::GetFrameHeight());
                if (ImGui::RadioButton(name,modes.active()==id))
                    run("preview.mode",{{"id",id}});
                view.observe("preview.mode."+id);
            }
            ImGui::Separator();
        }
        try {
            if (header(view,busy)) controls(view);
        } catch (const std::exception& ex) { error_ = ex.what(); }
        ImGui::EndDisabled();
        if (!error_.empty()) ui::resultMessage(ui::tr(error_.c_str()),true);
    }

private:
    EditorSession& session_;
    bool firstDraw_=true;
    CurveEditor curve_, layout_;
    std::string selection_, asset_, error_;
    bool run(const std::string& command, Json args=Json::object(), const std::string& merge={}) {
        auto result = session_.edit(command,std::move(args),merge);
        if (result) error_.clear();
        else error_ = result.diagnostics.empty() ? "Operation failed." : result.diagnostics.front().value("message","Operation failed.");
        return bool(result);
    }

    // Keep Scene in view during creation and tuning. Honour custom layouts
    // and leave any subsequent manual docking or splitter change intact.
    static void dockBesideScene(float dpi) {
        const auto* inspector = ImGui::FindWindowByName("###inspector");
        if (!inspector || !inspector->DockNode) return;
        const auto* previous = ImGui::FindWindowByName("###vfx-editor");
        const auto* scene = ImGui::FindWindowByName("###viewport");
        if (previous && (!scene || previous->DockId!=scene->DockId)) return;
        const auto* dock = inspector->DockNode;
        const auto* parent = dock->ParentNode;
        if (!parent || parent->SplitAxis!=ImGuiAxis_X || parent->ChildNodes[1]!=dock ||
            !parent->ChildNodes[0]->HasCentralNodeChild) return;
        const auto size = ImGui::GetMainViewport()->Size;
        const auto initial = EditorWorkspace::layout(size.x,size.y,dpi);
        const float width = std::min(460*dpi,parent->Size.x*.32F);
        if (std::abs(dock->Size.x-initial.right)<=2 && width>dock->Size.x && dock->Size.y>0)
            ImGui::DockBuilderSetNodeSize(dock->ID,{width,dock->Size.y});
        ImGui::SetNextWindowDockID(dock->ID);
    }

    bool button(const EditorPanelUi& view, const char* label, const std::string& name,
                Style style=Style::Default, bool disabled=false) {
        const bool pressed = ui::button(ui::tr(label),{style,false,disabled});
        view.observe("vfx."+name);
        return pressed;
    }

    void create(const std::string& node={}) {
        if (node.empty() ? run("vfx.create") : run("vfx.attach",{{"node",node}})) {
            session_.selection().requestReveal();
            if (!run("vfx.preview",{{"action","play"}})) return;
            const auto* scene = ImGui::FindWindowByName("###viewport");
            if (!scene || !scene->DockId || scene->DockId!=ImGui::GetWindowDockID()) {
                auto& workspace = session_.workspace();
                workspace.setVisible("viewport",true);
                workspace.requestPanelFocus("viewport");
            }
        }
    }

    void empty(const EditorPanelUi& view, bool busy) {
        const auto& c = session_.context();
        const auto* reason = busy ? "Return to Edit mode and wait for imports to finish." :
            !c.isProject() || c.scenePath().extension()!=".azurelevel" ? "Open a project scene first." : nullptr;
        const auto* issue = reason ? reason : session_.documentService<Preview>().attachIssue(c);
        ui::EmptyStateCardSpec card{ui::tr("Particle System"),
            ui::tr("Create a GameObject and preview its particles, or attach an emitter to an empty GameObject or a rigid particle pool."),
            ui::tr("Create Particle System"),ui::tr("Attach to Selected Object"),reason!=nullptr,issue!=nullptr};
        if (reason) card.primaryTooltip = ui::tr(reason);
        if (issue) card.secondaryTooltip = ui::tr(issue);
        const auto action = ui::emptyStateCard(card);
        observeCard(view,card);
        if (action == ui::EmptyStateAction::Primary) create();
        if (action == ui::EmptyStateAction::Secondary) create(c.selectedNode()->id);
    }

    // The shared widget ends its child before returning. Keep the input replay
    // targets on the rendered buttons, including the narrow stacked layout.
    static void observeCard(const EditorPanelUi& view, const ui::EmptyStateCardSpec& card) {
        const auto& children = ImGui::GetCurrentWindow()->DC.ChildWindows;
        if (!view.observeRect || children.empty()) return;
        const auto& dc = children.back()->DC;
        const auto end = dc.CursorPosPrevLine;
        const float x = dc.CursorStartPos.x;
        const float first = ui::buttonWidth(card.primary.c_str()), second = ui::buttonWidth(card.secondary.c_str());
        const float h = ImGui::GetFrameHeight(), gap = ImGui::GetStyle().ItemSpacing.x;
        const bool stacked = end.x-x+1 < first+second+gap;
        if (stacked) {
            view.observeRect("vfx.create",{x,end.y-ImGui::GetFrameHeightWithSpacing(),end.x-x,h});
            view.observeRect("vfx.attach",{x,end.y,end.x-x,h});
        } else {
            view.observeRect("vfx.create",{end.x-second-gap-first,end.y,first,h});
            view.observeRect("vfx.attach",{end.x-second,end.y,second,h});
        }
    }

    bool header(const EditorPanelUi& view, bool busy) {
        const auto& c = session_.context();
        const auto* node = c.selectedNodes().size()==1 ? c.selectedNode() : nullptr;
        const bool bound = emitter(node)!=nullptr;
        if (bound) {
            const auto& info = session_.documentService<Preview>().cache.inspect(c,*node);
            const auto width = ImGui::GetContentRegionAvail().x;
            const bool compact = width < 190*view.dpi + 2*ImGui::CalcTextSize(info.reference.c_str()).x;
            const auto file = compact ? info.reference.substr(info.reference.rfind('/')+1) : info.reference;
            const auto action = ui::assetBindingBar({file,node->name.empty() ? node->id : node->name,c.dirty(),
                [&]{ run("reference.reveal",{{"kind","node"},{"id",node->id}}); }});
            view.observe("vfx.save");
            if (action==ui::AssetBindingAction::Save) { run("document.save"); return false; }
            if (action==ui::AssetBindingAction::Ping) {
                if (!info.asset.empty()) run("reference.reveal",{{"kind","asset"},{"id",info.asset}});
                else run("reference.reveal",{{"kind","node"},{"id",node->id}});
                return false;
            }
            if (action==ui::AssetBindingAction::SelectObject) return false;
            if (compact) ImGui::TextWrapped("%s  /  %s",ui::tr(c.dirty() ? "Scene modified" : "Scene saved"),
                                           info.reference.c_str());
            if (button(view,"Create Particle System","create",Style::Primary)) { create(); return false; }
            ui::nextToolbarItem(ui::buttonWidth(ui::tr("Undo")));
        }
        if (button(view,"Undo","undo",Style::Default,!c.canUndo())) { run("history.undo"); return false; }
        ui::nextToolbarItem(ui::buttonWidth(ui::tr("Redo")));
        if (button(view,"Redo","redo",Style::Default,!c.canRedo())) { run("history.redo"); return false; }
        ImGui::SetNextItemWidth(-1);
        const auto* selected = bound ? (node->name.empty() ? node->id : node->name).c_str()
                                     : ui::tr("Select a Particle System");
        if (ImGui::BeginCombo("##emitters",selected)) {
            std::string target;
            for (const auto& n : c.scene().nodes) {
                if (!emitter(&n)) continue;
                const auto name = n.name.empty() ? n.id : n.name+"  ("+n.id+")";
                if (ImGui::Selectable(name.c_str(),&n==node)) target=n.id;
            }
            ImGui::EndCombo();
            if (!target.empty()) { run("node.select",{{"id",target}}); return false; }
        }
        if (!bound) empty(view,busy);
        return bound;
    }

    void controls(const EditorPanelUi& view) {
        const auto& c = session_.context();
        const auto* node = c.selectedNode();
        auto& preview = session_.documentService<Preview>();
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
        const bool editable = info.recipe && node->instanceOf.empty();
        const bool wide = ImGui::GetContentRegionAvail().x>=1040*view.dpi &&
            ImGui::BeginTable("vfx-dock",2,ImGuiTableFlags_BordersInnerV);
        if (wide) {
            ImGui::TableSetupColumn(ui::tr("Preview"),ImGuiTableColumnFlags_WidthFixed,268*view.dpi);
            ImGui::TableSetupColumn(ui::tr("Parameters"),ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableNextColumn();
        }
        const bool selectedMode=session_.plugins().previewModes().active()=="vfx-editor";
        {
            const bool playing = selectedMode && preview.running() && preview.active();
            bool first = true;
            for (const auto& action : {std::pair{playing?"Pause":"Play",playing?"pause":"play"},
                 {"Step","step"},{"Reset","reset"},{"Scene Time","release"}}) {
                if (!first) ui::nextToolbarItem(ui::buttonWidth(ui::tr(action.first)));
                first = false;
                if (button(view,action.first,action.second,Style::Toolbar)) run("vfx.preview",{{"action",action.second}});
            }
            float time = float(preview.seconds());
            ImGui::SetNextItemWidth(-1);
            if (ImGui::SliderFloat("##time",&time,0,std::max(2.F,e.lifetime+e.delay),"%.3f s"))
                run("vfx.preview",{{"action","seek"},{"seconds",time}});
            view.observe("vfx.seek");
        }
        ImGui::TextDisabled(ui::tr("%u slots  /  %d frames  /  %s"),unsigned(info.roots/e.atlasFrames),e.atlasFrames,
                            ui::tr(!selectedMode?"Suspended":preview.active()?"Preview":"Scene"));
        if (wide) ImGui::TableNextColumn();
        if (!ImGui::BeginTabBar("##vfx")) {
            if (wide) ImGui::EndTable();
            return;
        }
        ImGui::PushItemWidth(-91*view.dpi);
        const auto tab = [&](const char* title,const char* name) {
            const bool active = ImGui::BeginTabItem(ui::tr(title));
            view.observe(std::string("vfx.tab.")+name);
            return active;
        };
        if (tab("Emission","source")) {
            source(view,e,owner,wide);
            ImGui::EndTabItem();
        }
        if (tab("Lifetime","curve")) {
            const bool row = wide && ImGui::BeginTable("curve-tools",3,ImGuiTableFlags_BordersInnerV);
            if (row) ImGui::TableNextColumn();
            if (editable) {
                if (curve_.draw(view,row)) apply(curve_.draft,owner);
            } else ImGui::TextWrapped("%s",ui::tr("This pool uses the model material. Create a new Particle System to edit RGBA keys."));
            if (row) ImGui::TableNextColumn();
            scalar(view,owner,"grow","Grow",e.grow,0,1);
            scalar(view,owner,"shrink","Shrink",e.shrink,0,1);
            scalar(view,owner,"fadeIn","Fade In",e.fadeIn,0,1);
            scalar(view,owner,"fadeOut","Fade Out",e.fadeOut,0,1);
            if (row) ImGui::EndTable();
            ImGui::EndTabItem();
        }
        if (tab("Pool","pool")) {
            const bool row = wide && ImGui::BeginTable("pool-tools",3,ImGuiTableFlags_BordersInnerV);
            if (row) ImGui::TableNextColumn();
            if (editable) {
                if (layout_.layout(view,row)) apply(layout_.draft,owner);
            } else {
                int frames=e.atlasFrames;
                if (ImGui::InputInt(ui::tr("Frames"),&frames)) change(owner,"atlasFrames",frames);
            }
            scalar(view,owner,"atlasCycles","Atlas Cycles",e.atlasCycles,.001F,256);
            if (row) ImGui::EndTable();
            ImGui::EndTabItem();
        }
        if (tab("Timing","timing")) {
            timing(view,e,owner,wide);
            ImGui::EndTabItem();
        }
        ImGui::PopItemWidth();
        ImGui::EndTabBar();
        if (wide) ImGui::EndTable();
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
        if (ImGui::DragFloat(ui::tr(label),&value,step,lo,hi,"%.3f",ImGuiSliderFlags_AlwaysClamp))
            change(owner,field,value,true);
        view.observe(std::string("vfx.")+field);
        if (ImGui::IsItemDeactivatedAfterEdit()) session_.edits().endContinuousEdit();
    }
    void source(const EditorPanelUi& view, Emitter e, const std::string& owner, bool wide) {
        const bool row = wide && ImGui::BeginTable("source-tools",4,ImGuiTableFlags_BordersInnerV);
        if (row) ImGui::TableNextColumn();
        const auto flag = [&](const char* field,const char* label,bool value) {
            if (ImGui::Checkbox(ui::tr(label),&value)) change(owner,field,value);
            view.observe(std::string("vfx.")+field);
        };
        const auto vector = [&](const char* field,const char* label,Emitter::Vec3 value,float lo,float hi) {
            if (ImGui::DragFloat3(ui::tr(label),value.data(),.02F,lo,hi,"%.2f",ImGuiSliderFlags_AlwaysClamp))
                change(owner,field,value,true);
            view.observe(std::string("vfx.")+field);
            if (ImGui::IsItemDeactivatedAfterEdit()) session_.edits().endContinuousEdit();
        };
        flag("enabled","Enabled",e.enabled);
        ui::nextToolbarItem(ui::buttonWidth(ui::tr("Prewarm"))+ImGui::GetFrameHeight());
        flag("prewarm","Prewarm",e.prewarm);
        ui::nextToolbarItem(ui::buttonWidth(ui::tr("World Gravity"))+ImGui::GetFrameHeight());
        flag("worldAcceleration","World Gravity",e.worldAcceleration);
        const bool sphere = internal::vectorLength(e.direction)<1e-6F;
        if (ImGui::RadioButton(ui::tr("Box"),!sphere)) change(owner,"direction",{0,1,0});
        view.observe("vfx.box");
        ImGui::SameLine();
        if (ImGui::RadioButton(ui::tr("Sphere"),sphere)) change(owner,"direction",{0,0,0});
        view.observe("vfx.sphere");
        ui::nextToolbarItem(ui::buttonWidth(ui::tr("Billboard"))+ImGui::GetFrameHeight());
        bool billboard = e.billboard;
        if (ImGui::Checkbox(ui::tr("Billboard"),&billboard)) run("vfx.patch",{{"node",owner},
            {"fields",{{"billboard",billboard},{"upright",false},{"alignDirection",false}}}});
        view.observe("vfx.billboard");
        scalar(view,owner,"rate","Rate",e.rate,0,4096,.25F);
        scalar(view,owner,"lifetime","Lifetime (s)",e.lifetime,std::max(.001F,e.lifetimeMin),3600);
        if (row) ImGui::TableNextColumn();
        vector("origin","Origin",e.origin,-10000,10000);
        vector("extent","Extent",e.extent,0,10000);
        if (!sphere) vector("direction","Direction",e.direction,-1,1);
        vector("velocity","Velocity",e.velocity,-1000,1000);
        if (row) ImGui::TableNextColumn();
        vector("acceleration","Gravity",e.acceleration,-1000,1000);
        scalar(view,owner,"speedMin","Min Speed",e.speedMin,0,e.speedMax);
        scalar(view,owner,"speedMax","Max Speed",e.speedMax,e.speedMin,1000);
        scalar(view,owner,"spread","Spread",e.spread,0,1);
        if (row) ImGui::TableNextColumn();
        scalar(view,owner,"sizeMin","Min Size",e.sizeMin,.0001F,e.sizeMax,.002F);
        scalar(view,owner,"sizeMax","Max Size",e.sizeMax,e.sizeMin,10000,.002F);
        scalar(view,owner,"lifetimeMin","Min Lifetime",e.lifetimeMin,0,e.lifetime);
        if (e.billboard) flag("upright","Upright",e.upright);
        else flag("alignDirection","Align to Direction",e.alignDirection);
        if (row) ImGui::EndTable();
    }
    void timing(const EditorPanelUi& view, Emitter e, const std::string& owner, bool wide) {
        const bool row = wide && ImGui::BeginTable("timing-tools",3,ImGuiTableFlags_BordersInnerV);
        if (row) ImGui::TableNextColumn();
        scalar(view,owner,"speed","Speed",e.speed,0,16);
        scalar(view,owner,"delay","Delay (s)",e.delay,0,86400);
        if (ImGui::InputInt(ui::tr("Seed"),&e.seed)) change(owner,"seed",e.seed);
        if (row) ImGui::TableNextColumn();
        scalar(view,owner,"drag","Drag",e.drag,0,100);
        scalar(view,owner,"spin","Spin",e.spin,-100,100);
        scalar(view,owner,"noise","Noise",e.noise,0,100);
        scalar(view,owner,"orbit","Orbit",e.orbit,-100,100);
        if (row) ImGui::TableNextColumn();
        if (!e.rate) {
            if (ImGui::InputInt(ui::tr("Count"),&e.count)) change(owner,"count",e.count);
            if (ImGui::InputInt(ui::tr("Cycles"),&e.cycles)) change(owner,"cycles",e.cycles);
            scalar(view,owner,"interval","Interval",e.interval,.001F,86400);
            scalar(view,owner,"period","Period",e.period,0,86400);
        } else ImGui::TextWrapped("%s",ui::tr("Set Rate to 0 to enable bursts."));
        if (row) ImGui::EndTable();
    }
};
}

std::unique_ptr<IEditorPanel> makePanel(EditorSession& session) { return std::make_unique<Panel>(session); }
}
