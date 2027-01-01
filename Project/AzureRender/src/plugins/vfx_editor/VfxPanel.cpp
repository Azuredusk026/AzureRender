#include "EmitterPreview.hpp"
#include "LifetimeCurve.hpp"
#include "ParticleWidgets.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPlugins.hpp"
#include "ui/Containers.hpp"
#include <imgui_internal.h>
#include <algorithm>
#include <array>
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
        ui::ScopedDisabled locked(busy,caption("Return to Edit mode and wait for imports to finish.",
                                                "請回到編輯模式並等待匯入完成。"));
        try {
            if (header(view,busy)) controls(view);
        } catch (const std::exception& ex) {
            error_ = ex.what();
            ui::resultMessage(ui::tr(error_.c_str()),true);
        }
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
        const auto* issue = session_.documentService<Preview>().attachIssue(c);
        const auto* reason = busy ? caption("Return to Edit mode and wait for imports to finish.",
                                            "請回到編輯模式並等待匯入完成。") :
            !c.isProject() || c.scenePath().extension()!=".azurelevel" ?
            caption("Open a project scene first.", "請先開啟專案場景。") : nullptr;
        auto* attachTip = caption("Assign a particle emitter to the selected GameObject.", "將粒子發射器附加至所選遊戲物件。");
        if (issue) {
            const std::string_view problem = issue;
            if (problem == "Select one GameObject in the Hierarchy.")
                attachTip = caption(issue,"請在階層中選取一個遊戲物件。");
            else if (problem == "Choose a GameObject outside the Prefab to generate a particle pool.")
                attachTip = caption(issue,"請選取預製物件外的遊戲物件以產生粒子池。");
            else attachTip = caption(issue,"請選取空白遊戲物件或相容的剛性粒子池。保留現有網格。");
        }
        ui::EmptyStateCardSpec card{ui::tr("Particle System"),
            caption("Create a GameObject and preview its particles, or attach an emitter to an empty GameObject or a rigid particle pool.",
                    "建立遊戲物件並預覽粒子，或將發射器附加至空白遊戲物件或剛性粒子池。"),
            caption("Create Particle System","建立粒子系統"),caption("Attach to Selected Object","附加至所選物件"),
            reason!=nullptr,reason!=nullptr || issue!=nullptr};
        card.primaryTooltip = reason ? reason : caption("Create a new emitter and start the preview.","建立發射器並開始預覽。");
        card.secondaryTooltip = reason ? reason : attachTip;
        if (ui::buttonWidth(card.secondary.c_str()) + 56 * view.dpi > ImGui::GetContentRegionAvail().x)
            card.secondary = caption("Attach to Selection","附加至選取項目");
        if (ui::buttonWidth(card.primary.c_str()) + 56 * view.dpi > ImGui::GetContentRegionAvail().x)
            card.primary = caption("Create Emitter","建立發射器");
        const auto action = ui::emptyStateCard(card);
        observeCard(view,card);
        if (action == ui::EmptyStateAction::Primary) create();
        if (action == ui::EmptyStateAction::Secondary) create(c.selectedNode()->id);
    }

    static void observeCard(const EditorPanelUi& view, const ui::EmptyStateCardSpec& card) {
        const auto& children = ImGui::GetCurrentWindow()->DC.ChildWindows;
        if (!view.observeRect || children.empty()) return;
        const auto* child = children.back();
        const auto& dc = child->DC;
        const auto end = dc.CursorPosPrevLine;
        const auto dpi = ImGui::GetStyle().FontScaleDpi;
        const auto space = child->WorkRect.GetWidth();
        const auto gap = ImGui::GetStyle().ItemSpacing;
        const auto height = std::max(22 * dpi, ImGui::GetFrameHeight());
        const auto first = std::min(space, ui::buttonWidth(card.primary.c_str()) + 12 * dpi);
        const auto second = std::min(space, ui::buttonWidth(card.secondary.c_str()) + 12 * dpi);
        const bool stack = first + second + gap.x > space;
        const auto x = stack ? dc.CursorStartPos.x + std::floor((space - first) * .5F) : end.x - second - gap.x - first;
        view.observeRect("vfx.create", {x, stack ? end.y - height - gap.y : end.y, first, height});
        view.observeRect("vfx.attach", {end.x - second, end.y, second, height});
    }

    bool pickEmitter(const EditorPanelUi& view, bool open) {
        if (open) ImGui::OpenPopup("##emitters");
        if (!ImGui::BeginPopup("##emitters")) return false;
        const auto& c = session_.context();
        std::string target;
        for (const auto& n : c.scene().nodes) {
            if (!emitter(&n)) continue;
            const auto name = n.name.empty() ? n.id : n.name+"  ("+n.id+")";
            if (ImGui::Selectable(name.c_str(), &n == c.selectedNode())) target = n.id;
            view.observe("vfx.emitter." + n.id);
            hint(caption("Select this Particle System in the scene.","在場景中選取此粒子系統。"));
        }
        ImGui::EndPopup();
        if (target.empty()) return false;
        run("node.select",{{"id",target}});
        return true;
    }

    bool toolbar(const EditorPanelUi& view, const Emitter* e) {
        const auto& c = session_.context();
        auto& preview = session_.documentService<Preview>();
        const auto& modes = session_.plugins().previewModes();
        const bool playing = modes.active()=="vfx-editor" && preview.running() && preview.active();
        const bool hasSystems = e || std::any_of(c.scene().nodes.begin(), c.scene().nodes.end(),
            [](const auto& node){return emitter(&node)!=nullptr;});
        const auto* choose = caption("Select Particle System…","選取粒子系統…");
        const auto* chooseTip = hasSystems ? caption("Choose another emitter in this scene.","選取此場景中的其他發射器。") :
                                            caption("Create or attach a Particle System first.","請先建立或附加粒子系統。");
        struct Tool { const char *label, *action, *tip; };
        const std::array<Tool,3> tools{{
            {ui::tr(playing ? "Pause" : "Play"),playing ? "pause" : "play",
             playing ? caption("Pause at the current preview time.","在目前預覽時間暫停。") :
                       caption("Play the selected emitter in Scene.","在場景檢視中預覽所選發射器。")},
            {ui::tr("Step"),"step",caption("Advance by one frame (1/60 second) and pause.","前進一個影格（1/60 秒）並暫停。")},
            {ui::tr("Reset"),"reset",caption("Pause and return to the start of the preview.","暫停並回到預覽起點。")}
        }};
        std::string action, mode;
        const auto seek = [&](float width) {
            float time = float(preview.seconds());
            ImGui::SetNextItemWidth(width);
            if (ImGui::SliderFloat("##time",&time,0,std::max(2.F,e->lifetime+e->delay),caption("%.2f s","%.2f 秒")))
                run("vfx.preview",{{"action","seek"},{"seconds",time}});
            view.observe("vfx.seek");
            hint(caption("Drag to pause and preview a time in seconds.","拖曳以暫停並預覽指定秒數。"));
        };
        if (ui::beginToolbarStrip("##particle-playback")) {
            const auto start = ImGui::GetCursorScreenPos();
            const auto gap = ImGui::GetStyle().ItemSpacing.x;
            const auto overflowX = start.x + std::max(0.F,ImGui::GetContentRegionAvail().x - 1.2F * ImGui::GetFrameHeight());
            auto room = overflowX - start.x;
            std::size_t shown = 0;
            bool inlineSeek = false;
            const bool inlineSelect = !e && room >= ui::buttonWidth(choose) + gap;
            if (e) {
                for (const auto& tool : tools) {
                    const auto width = ui::buttonWidth(tool.label) + gap;
                    if (room < width) break;
                    if (shown) ImGui::SameLine();
                    if (ui::button(tool.label, {shown ? Style::Toolbar : Style::Primary,false,false,tool.tip}))
                        action = tool.action;
                    view.observe(std::string("vfx.") + tool.action);
                    room -= width;
                    ++shown;
                }
                inlineSeek = shown==tools.size() && room >= 74 * view.dpi + 2 * gap + 1;
                if (inlineSeek) {
                    ui::toolbarSeparator();
                    seek(std::min(340 * view.dpi,room - 2 * gap - 1));
                }
            } else if (inlineSelect) {
                if (ui::button(choose,{Style::Toolbar,false,!hasSystems,chooseTip})) action = "select";
                view.observe("vfx.select");
            }
            if (shown || inlineSelect) ImGui::SameLine();
            ImGui::SetCursorScreenPos({overflowX,start.y});
            ui::toolbarOverflowMenu("##particle-actions",[&] {
                const auto item = [&](const char* label, const char* key, const char* help, bool enabled=true, bool checked=false) {
                    if (ImGui::MenuItem(label,nullptr,checked,enabled)) action = key;
                    view.observe(std::string("vfx.") + key);
                    hint(help);
                };
                if (e) {
                    ImGui::SeparatorText(ui::tr("Preview"));
                    for (auto i=shown; i<tools.size(); ++i) item(tools[i].label,tools[i].action,tools[i].tip);
                    if (!inlineSeek) seek(192 * view.dpi);
                    item(caption("Use Scene Time","使用場景時間"),"release",preview.active() ?
                        caption("Stop the local preview and follow scene time.","停止本機預覽並跟隨場景時間。") :
                        caption("Already following scene time.","已在使用場景時間。"),preview.active(),!preview.active());
                }
                if (modes.sources().size()>1) {
                    ImGui::SeparatorText(caption("Scene Preview","場景預覽"));
                    for (const auto& row : session_.plugins().packageReport().at("packages")) {
                        const auto& id=row.at("id").get_ref<const std::string&>();
                        if (!modes.sources().count(id)) continue;
                        const auto* name = ui::tr(id=="vfx-editor" ? "Particle System" :
                            row.at("english").get_ref<const std::string&>().c_str());
                        if (ImGui::MenuItem(name,nullptr,modes.active()==id)) mode = id;
                        view.observe("preview.mode."+id);
                        hint(caption("Switch the preview shown in Scene.","切換場景檢視中的預覽來源。"));
                    }
                }
                ImGui::SeparatorText(caption("Edit","編輯"));
                if (!inlineSelect) item(choose,"select",chooseTip,hasSystems);
                if (e) item(caption("Create Particle System","建立粒子系統"),"create",
                            caption("Create a new emitter and start the preview.","建立發射器並開始預覽。"));
                item(ui::tr("Undo"),"undo",c.canUndo() ? caption("Undo the last edit.","復原上一次編輯。") :
                    caption("Nothing to undo.","沒有可復原的操作。"),c.canUndo());
                item(ui::tr("Redo"),"redo",c.canRedo() ? caption("Repeat the last undone edit.","重做上次復原的編輯。") :
                    caption("Nothing to redo.","沒有可重做的操作。"),c.canRedo());

                // Keep tall menus on screen after their contents have been measured.
                const auto* popupWork = ImGui::GetWindowViewport();
                const auto popupPos = ImGui::GetWindowPos();
                const float limitY = popupWork->WorkPos.y + std::max(0.F, popupWork->WorkSize.y - ImGui::GetWindowHeight());
                const float popupY = std::clamp(popupPos.y, popupWork->WorkPos.y, limitY);
                if (popupY != popupPos.y) ImGui::SetWindowPos({popupPos.x, popupY});
            },caption("Particle System actions and scene preview","粒子系統操作和場景預覽"));
            view.observe("vfx.overflow");
        }
        ui::endToolbarStrip();
        view.observe("vfx.toolbar");
        // Selection and history edits can replace the scene. Close the popup
        // and strip first, then re-read the selection on the next frame.
        if (pickEmitter(view,action=="select")) return false;
        if (action=="create") { create(); return false; }
        if (action=="undo" || action=="redo") { run("history."+action); return false; }
        if (!mode.empty()) run("preview.mode",{{"id",mode}});
        if (!action.empty() && action!="select") run("vfx.preview",{{"action",action}});
        return true;
    }

    bool header(const EditorPanelUi& view, bool busy) {
        const auto& c = session_.context();
        const auto* node = c.selectedNodes().size()==1 ? c.selectedNode() : nullptr;
        const auto* e = emitter(node);
        if (e) {
            const auto& info = session_.documentService<Preview>().cache.inspect(c,*node);
            const auto action = ui::assetBindingBar({info.reference,node->name.empty() ? node->id : node->name,c.dirty(),
                [&]{ run("reference.reveal",{{"kind","node"},{"id",node->id}}); }});
            view.observe("vfx.save");
            if (action==ui::AssetBindingAction::Save) { run("document.save"); return false; }
            if (action==ui::AssetBindingAction::Ping) {
                if (!info.asset.empty()) run("reference.reveal",{{"kind","asset"},{"id",info.asset}});
                else run("reference.reveal",{{"kind","node"},{"id",node->id}});
                return false;
            }
            if (action==ui::AssetBindingAction::SelectObject) return false;
        }
        if (!toolbar(view,e)) return false;
        if (!error_.empty()) ui::resultMessage(ui::tr(error_.c_str()),true);
        if (!e) empty(view,busy);
        return e!=nullptr;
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
        const auto roots = info.roots;
        const auto page = [&](const char* title, const char* name, auto draw) {
            const bool active = ImGui::BeginTabItem(title);
            view.observe(std::string("vfx.tab.")+name);
            if (!active) return;
            {
                ui::ChildScope content(name);
                if (content) draw(ImGui::GetContentRegionAvail().x >= 1040 * view.dpi);
            }
            ImGui::EndTabItem();
        };
        if (session_.plugins().previewModes().active()!="vfx-editor")
            ImGui::TextWrapped("%s",caption("Another tool is previewing in Scene. Press Play to switch back.",
                                            "場景檢視正在預覽其他工具。按播放可切換回來。"));
        if (!ImGui::BeginTabBar("##vfx",ImGuiTabBarFlags_FittingPolicyScroll)) return;
        page(caption("Emission","發射"),"source",[&](bool wide) {
            source(view,e,owner,wide);
        });
        page(ui::tr("Lifetime"),"curve",[&](bool wide) {
            const bool row = wide && ImGui::BeginTable("curve-tools",3,ImGuiTableFlags_BordersInnerV);
            if (row) ImGui::TableNextColumn();
            if (editable) {
                if (curve_.draw(view,row)) apply(curve_.draft,owner);
            } else ImGui::TextWrapped("%s",caption("This pool uses the model material. Create a new Particle System to edit color keys.",
                                                   "此粒子池使用模型材質。建立粒子系統後可編輯顏色關鍵影格。"));
            if (row) ImGui::TableNextColumn();
            scalar(view,owner,"grow",caption("Grow","放大"),e.grow,0,1);
            scalar(view,owner,"shrink",caption("Shrink","縮小"),e.shrink,0,1);
            scalar(view,owner,"fadeIn",caption("Fade In","淡入"),e.fadeIn,0,1);
            scalar(view,owner,"fadeOut",caption("Fade Out","淡出"),e.fadeOut,0,1);
            if (row) ImGui::EndTable();
        });
        page(caption("Pool","粒子池"),"pool",[&](bool wide) {
            ImGui::TextDisabled(caption("%u particles  /  %d frames per particle","%u 個粒子  /  每個粒子 %d 個影格"),
                                unsigned(roots/e.atlasFrames),e.atlasFrames);
            const bool row = wide && ImGui::BeginTable("pool-tools",3,ImGuiTableFlags_BordersInnerV);
            if (row) ImGui::TableNextColumn();
            if (editable) {
                if (layout_.layout(view,row)) apply(layout_.draft,owner);
            } else number(view,owner,"atlasFrames",caption("Frames","影格數"),e.atlasFrames);
            scalar(view,owner,"atlasCycles",caption("Atlas Cycles","圖集週期"),e.atlasCycles,.001F,256);
            if (row) ImGui::EndTable();
        });
        page(caption("Timing","時間"),"timing",[&](bool wide) {
            timing(view,e,owner,wide);
        });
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
                float value,float lo,float hi,float step=.01F,const char* tip=nullptr) {
        property(view,field,label,[&] {
            if (ImGui::DragFloat("##value",&value,step,lo,hi,"%.3f",ImGuiSliderFlags_AlwaysClamp))
                change(owner,field,value,true);
            if (ImGui::IsItemDeactivatedAfterEdit()) session_.edits().endContinuousEdit();
        },tip);
    }
    void number(const EditorPanelUi& view, const std::string& owner,const char* field,const char* label,int value) {
        property(view,field,label,[&] {
            if (ImGui::InputInt("##value",&value)) change(owner,field,value);
        });
    }
    void source(const EditorPanelUi& view, const Emitter& e, const std::string& owner, bool wide) {
        const bool row = wide && ImGui::BeginTable("source-tools",3,ImGuiTableFlags_BordersInnerV);
        if (row) ImGui::TableNextColumn();
        const auto flag = [&](const char* field,const char* label,bool value,const char* explanation) {
            property(view,field,label,[&] {
                if (ImGui::Checkbox("##enabled",&value)) change(owner,field,value);
            },explanation);
        };
        const auto vector = [&](const char* field,const char* label,Emitter::Vec3 value,float lo,float hi) {
            property(view,field,label,[&] {
                if (ImGui::DragFloat3("##value",value.data(),.02F,lo,hi,"%.2f",ImGuiSliderFlags_AlwaysClamp))
                    change(owner,field,value,true);
                if (ImGui::IsItemDeactivatedAfterEdit()) session_.edits().endContinuousEdit();
            },caption("Drag the X, Y and Z components.","拖曳 X、Y、Z 分量。"));
        };
        flag("enabled",ui::tr("Enabled"),e.enabled,caption("Enable particle emission.","啟用粒子發射。"));
        const bool sphere = internal::vectorLength(e.direction)<1e-6F;
        property(view,"shape",ui::tr("Shape"),[&] {
            const auto width = std::max(1.F,std::floor(ImGui::GetContentRegionAvail().x * .5F));
            ImGui::BeginGroup();
            if (ui::segmentButton(caption("Box","盒體"),0,2,!sphere,{width,0}) && sphere)
                change(owner,"direction",{0,1,0});
            view.observe("vfx.box");
            hint(caption("Emit in a chosen direction within a box.","在盒體內沿指定方向發射。"));
            ImGui::SameLine(0,0);
            if (ui::segmentButton(ui::tr("Sphere"),1,2,sphere,{width,0}) && !sphere)
                change(owner,"direction",{0,0,0});
            view.observe("vfx.sphere");
            hint(caption("Emit in all directions.","向所有方向發射。"));
            ImGui::EndGroup();
        });
        scalar(view,owner,"rate",caption("Rate","發射速率"),e.rate,0,4096,.25F,
               caption("Particles per second. Set to zero for bursts.","每秒發射的粒子數。設為零可改用爆發模式。"));
        scalar(view,owner,"lifetime",caption("Lifetime (s)","壽命（秒）"),e.lifetime,std::max(.001F,e.lifetimeMin),3600);
        scalar(view,owner,"lifetimeMin",caption("Min Lifetime","最短壽命"),e.lifetimeMin,0,e.lifetime);
        flag("prewarm",ui::tr("Prewarm"),e.prewarm,caption("Start with particles already in the scene.","從已有粒子的狀態開始。"));
        if (row) ImGui::TableNextColumn();
        vector("origin",caption("Origin","原點"),e.origin,-10000,10000);
        vector("extent",caption("Extent","範圍"),e.extent,0,10000);
        if (!sphere) vector("direction",caption("Direction","方向"),e.direction,-1,1);
        vector("velocity",caption("Velocity","速度"),e.velocity,-1000,1000);
        vector("acceleration",caption("Gravity","重力"),e.acceleration,-1000,1000);
        flag("worldAcceleration",caption("World Gravity","世界重力"),e.worldAcceleration,
             caption("Apply gravity in world space.","在世界空間套用重力。"));
        if (row) ImGui::TableNextColumn();
        scalar(view,owner,"speedMin",caption("Min Speed","最低速度"),e.speedMin,0,e.speedMax);
        scalar(view,owner,"speedMax",caption("Max Speed","最高速度"),e.speedMax,e.speedMin,1000);
        scalar(view,owner,"spread",caption("Spread","擴散"),e.spread,0,1);
        scalar(view,owner,"sizeMin",caption("Min Size","最小尺寸"),e.sizeMin,.0001F,e.sizeMax,.002F);
        scalar(view,owner,"sizeMax",caption("Max Size","最大尺寸"),e.sizeMax,e.sizeMin,10000,.002F);
        property(view,"billboard",caption("Billboard","面向攝影機"),[&] {
            bool billboard = e.billboard;
            if (ImGui::Checkbox("##enabled",&billboard)) run("vfx.patch",{{"node",owner},
                {"fields",{{"billboard",billboard},{"upright",false},{"alignDirection",false}}}});
        },caption("Turn particles to face the camera.","讓粒子面向攝影機。"));
        if (e.billboard) flag("upright",caption("Upright","保持垂直"),e.upright,
                              caption("Keep billboards upright.","讓面向攝影機的粒子保持垂直。"));
        else flag("alignDirection",caption("Align to Direction","對齊發射方向"),e.alignDirection,ui::tr("Align mesh with emission"));
        if (row) ImGui::EndTable();
    }
    void timing(const EditorPanelUi& view, const Emitter& e, const std::string& owner, bool wide) {
        const bool row = wide && ImGui::BeginTable("timing-tools",3,ImGuiTableFlags_BordersInnerV);
        if (row) ImGui::TableNextColumn();
        scalar(view,owner,"speed",ui::tr("Speed"),e.speed,0,16);
        scalar(view,owner,"delay",caption("Delay (s)","延遲（秒）"),e.delay,0,86400);
        number(view,owner,"seed",caption("Random Seed","隨機種子"),e.seed);
        if (row) ImGui::TableNextColumn();
        scalar(view,owner,"drag",caption("Drag","阻力"),e.drag,0,100);
        scalar(view,owner,"spin",caption("Spin","自轉"),e.spin,-100,100);
        scalar(view,owner,"noise",caption("Noise","雜訊"),e.noise,0,100);
        scalar(view,owner,"orbit",caption("Orbit","公轉"),e.orbit,-100,100);
        if (row) ImGui::TableNextColumn();
        if (!e.rate) {
            number(view,owner,"count",caption("Burst Count","爆發數量"),e.count);
            number(view,owner,"cycles",caption("Cycles","週期數"),e.cycles);
            scalar(view,owner,"interval",caption("Interval","間隔"),e.interval,.001F,86400);
            scalar(view,owner,"period",caption("Period","週期"),e.period,0,86400);
        } else ImGui::TextWrapped("%s",caption("Set Rate to 0 in Emission to enable bursts.","將「發射」中的速率設為零可啟用爆發模式。"));
        if (row) ImGui::EndTable();
    }
};
}

std::unique_ptr<IEditorPanel> makePanel(EditorSession& session) { return std::make_unique<Panel>(session); }
} // namespace azurerender::vfx_editor
