#include "ui/localization/Localization.hpp"
#include "editor/panels/CorePanels.hpp"
#include "editor/ImGuiEditorLayer.hpp"
#include "ui/Widgets.hpp"
#include "ui/AdvancedInfo.hpp"
#include "runtime/AssetTypeRegistry.hpp"
#include "editor/graph/MaterialGraphModel.hpp"
#ifdef AZURERENDER_HAS_IMGUI
#include <imgui.h>
#include <algorithm>
#include <map>
#include <set>
namespace azurerender {
namespace {
// Profile image slots are contiguous. Appending and trimming the last entry
// preserve every earlier glTF texture index.
void profileImages(const EditorContext& context, nlohmann::json& images) {
    const auto& records = context.assets().records();
    const auto picker = [&](const std::string& slot, bool append) {
        ImGui::PushID(slot.c_str());
        const auto current = append ? std::string() : images.at(slot).at("asset").get<std::string>();
        const auto found = records.find(current);
        const auto* preview = append ? ui::tr("添加项目图片…") :
            found == records.end() ? ui::tr("缺失引用") : found->second.virtualPath.c_str();
        if (ImGui::BeginCombo(append ? "##append" : slot.c_str(), preview)) {
            bool available = false;
            for (const auto& [id, record] : records) {
                if (!assetTypeRegistry().matches(record.path, {"image"})) continue;
                available = true;
                if (ImGui::Selectable(record.virtualPath.c_str(), current == id)) {
                    images[slot]["asset"] = id;
                    if (append) images[slot]["usage"] = "albedo";
                }
            }
            if (!available) ImGui::TextDisabled("%s", ui::tr("请先导入图片资源。"));
            ImGui::EndCombo();
        }
        if (!append) {
            auto& usage = images[slot]["usage"];
            if (ImGui::BeginCombo(ui::tr("用途"), ui::tr(usage.get_ref<const std::string&>().c_str()))) {
                for (const auto* kind : {"albedo", "normal", "roughness", "emissive", "linear", "mask", "packed-normal"})
                    if (ImGui::Selectable(ui::tr(kind), usage == kind)) usage = kind;
                ImGui::EndCombo();
            }
        }
        ImGui::PopID();
    };
    for (std::size_t i = 0; i < images.size(); ++i) picker(std::to_string(i), false);
    if (images.size() < 64) picker(std::to_string(images.size()), true);
    if (!images.empty() && ui::button(ui::tr("移除最后一张图片"))) images.erase(std::to_string(images.size() - 1));
}

void materialGraphCanvas(EditorSession& session,const std::string& asset,const nlohmann::json& document,float scale){
    auto material=MaterialData::parse(document);
    auto graph=material.authoringGraph.is_null()?MaterialGraphModel::fromMaterial(material).encode():material.authoringGraph;
    ImGui::TextWrapped(ui::tr("拖动节点调整布局，通过连接设置输出参数和纹理。"));
    ImGui::BeginChild(ui::tr("Material graph canvas"),{0,260*scale},true,ImGuiWindowFlags_HorizontalScrollbar);
    const auto origin=ImGui::GetCursorScreenPos();auto* draw=ImGui::GetWindowDrawList();
    const auto position=[&](const nlohmann::json& node){return ImVec2(origin.x+node.at("position")[0].get<float>()*scale,origin.y+node.at("position")[1].get<float>()*scale);};
    const auto output=std::find_if(graph["nodes"].begin(),graph["nodes"].end(),[](const auto& node){return node.at("id")=="output";});
    for(const auto& link:graph["links"]){
        const auto source=std::find_if(graph["nodes"].begin(),graph["nodes"].end(),[&](const auto& node){return node.at("id")==link.at("source");});
        auto a=position(*source),b=position(*output);a.x+=150*scale;a.y+=25*scale;b.y+=25*scale;
        draw->AddBezierCubic(a,{a.x+60*scale,a.y},{b.x-60*scale,b.y},b,IM_COL32(90,180,230,255),2*scale);
    }
    bool changed=false;
    for(auto& node:graph["nodes"]){
        const auto id=node.at("id").get<std::string>();ImGui::PushID(id.c_str());auto p=position(node);
        ImGui::SetCursorScreenPos(p);ImGui::InvisibleButton("node",{150*scale,50*scale});
        if(ImGui::IsItemActive()&&ImGui::IsMouseDragging(0)){const auto delta=ImGui::GetMouseDragDelta();p.x+=delta.x;p.y+=delta.y;}
        draw->AddRectFilled(p,{p.x+150*scale,p.y+50*scale},id=="output"?IM_COL32(85,85,95,255):IM_COL32(30,65,95,255),5*scale);
        draw->AddText({p.x+8*scale,p.y+7*scale},IM_COL32_WHITE,id.c_str());
        if(ImGui::IsItemDeactivated()){const auto delta=ImGui::GetMouseDragDelta();if(std::abs(delta.x)+std::abs(delta.y)>1){node["position"]={node["position"][0].get<float>()+delta.x/scale,node["position"][1].get<float>()+delta.y/scale};changed=true;}}
        ImGui::PopID();
    }
    ImGui::SetCursorPos({1000*scale,1400*scale});ImGui::Dummy({1,1});ImGui::EndChild();
    for(const auto& field:material.parameters.items()){
        auto& links=graph["links"];const auto found=std::find_if(links.begin(),links.end(),[&](const auto& link){return link.at("slot")==field.key();});
        const auto current=found==links.end()?std::string("Default"):found->at("source").get<std::string>();
        if(ImGui::BeginCombo((std::string(ui::tr(field.key().c_str()))+" "+ui::tr("input")+"###"+field.key()+"-input").c_str(),ui::tr(current.c_str()))){
            if(ImGui::Selectable(ui::tr("Default"),found==links.end())){if(found!=links.end())links.erase(found);changed=true;}
            for(const auto& node:graph["nodes"]){
                if(node.at("kind")!="value"||node.at("value").type()!=field.value().type())continue;
                const auto id=node.at("id").get<std::string>();
                if(ImGui::Selectable(id.c_str(),current==id)){links.erase(std::remove_if(links.begin(),links.end(),[&](const auto& link){return link.at("slot")==field.key();}),links.end());links.push_back({{"source",id},{"target","output"},{"slot",field.key()}});changed=true;}
            }ImGui::EndCombo();
        }
    }
    if(changed)session.edit("material.graph",{{"asset",asset},{"graph",graph}});
    if(material.authoringGraph.is_null()&&ui::button(ui::tr("保存节点图")))session.edit("material.graph",{{"asset",asset},{"graph",graph}});
}
}
void ImGuiEditorLayer::openMaterialAsset(const std::string& asset){
    const auto result=session_->edit("material.describe",{{"asset",asset}});
    if(!result)return;
    auto& state=assetPanel_->presentation;
    state.materialAsset_=asset;
    state.materialSnapshot_=result.value;
    state.materialDialogRequested_=true;
}
void ImGuiEditorLayer::drawMaterialAssetPanel(){
    if(assetPanel_->presentation.materialDialogRequested_){ImGui::OpenPopup(ui::tr("Material asset"));assetPanel_->presentation.materialDialogRequested_=false;}
    const auto work=ImGui::GetMainViewport()->WorkSize;
    ImGui::SetNextWindowSize({std::min(620*dpi_,work.x-24*dpi_),std::min(760*dpi_,work.y-24*dpi_)},ImGuiCond_Always);
    if(!ImGui::BeginPopupModal(ui::tr("Material asset"),nullptr,ImGuiWindowFlags_NoResize))return;
    const auto label=[&](const std::string& id){const auto& records=session_->context().assets().records();const auto found=records.find(id);return found==records.end()?std::string(ui::tr("缺失引用")):found->second.virtualPath;};
    const auto refreshed=session_->edit("material.describe",{{"asset",assetPanel_->presentation.materialAsset_}});
    if(refreshed)assetPanel_->presentation.materialSnapshot_=refreshed.value;
    ImGui::BeginChild(ui::tr("Material parameters"),{0,-42*dpi_},false);
    if(assetPanel_->presentation.materialSnapshot_.contains("document")){
        const bool graphOpen=ImGui::CollapsingHeader(ui::tr("材质节点图"));observeWidget("material.graph.toggle");
        if(graphOpen)materialGraphCanvas(*session_,assetPanel_->presentation.materialAsset_,assetPanel_->presentation.materialSnapshot_.at("document"),dpi_);
        const auto& document = assetPanel_->presentation.materialSnapshot_.at("document");
        const auto& typeId = document.at("typeId").get_ref<const std::string&>();
        ImGui::TextUnformatted(ui::tr(MaterialTypeRegistry::builtins().type(typeId).label.c_str()));
        const auto observe = [this](const auto& id) { observeWidget(id); };
        ui::advancedInfo("material.advanced", observe, [&] {
            const auto copy = [this](const auto& value) { notifications_.copyId(value); };
            ui::readOnlyInfo(ui::tr("资源标识"), assetPanel_->presentation.materialAsset_, "material.copy-id", observe, copy);
            ui::readOnlyInfo(ui::tr("材质类型标识"), typeId, "material.copy-type", observe, copy);
            ui::readOnlyInfo(ui::tr("材质格式版本"), document.at("schemaVersion").dump(), "material.copy-version", observe, copy);
        });
        if (session_->developerServices().image) {
            // Loading and regenerating the preview must never move a control
            // between the pointer-down and pointer-up frames.
            const float side = 116.F * dpi_;
            const auto handle = session_->assetThumbnail(assetPanel_->presentation.materialAsset_);
            const auto texture = handle ? previewTexture(handle) : VK_NULL_HANDLE;
            if (texture) {
                ImGui::Image(static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(texture)), {side, side});
            } else {
                const auto origin = ImGui::GetCursorScreenPos();
                ImGui::Dummy({side, side});
                ImGui::GetWindowDrawList()->AddText(origin, ImGui::GetColorU32(ImGuiCol_TextDisabled),
                                                     ui::tr("正在准备预览…"));
            }
            observeWidget("material.preview");
        }
        const auto& materialDocument=assetPanel_->presentation.materialSnapshot_.at("document");
        if(materialDocument.at("typeId")=="azure.profile"){
            auto& state=assetPanel_->presentation;
            static const nlohmann::json::json_pointer profile("/materials/0/extras/azureRenderMaterial");
            const auto resetDraft = [&] {
                state.materialDraftAsset_ = state.materialAsset_;
                auto surface = materialDocument.at("surface");
                if (surface.contains(profile) && surface.at(profile).is_object()) surface.at(profile).erase("schemaVersion");
                state.materialSurfaceDraft_ = surface.dump(2);
                state.materialImagesDraft_ = materialDocument.at("textures");
                state.materialDraftError_.clear();
            };
            if (state.materialDraftAsset_ != state.materialAsset_) resetDraft();
            ImGui::TextWrapped("%s", ui::tr("编辑 glTF 材质参数。图片按列表顺序从零开始编号。"));
            ui::inputTextMultiline("##surface-document", state.materialSurfaceDraft_, {-1, 170*dpi_});
            observeWidget("material.surface.source");
            profileImages(session_->context(), state.materialImagesDraft_);
            observeWidget("material.surface.images");
            if(ui::button(ui::tr("应用画像"))){
                try{
                    auto candidate=MaterialData::parse(materialDocument);candidate.authoringGraph=nullptr;
                    auto draft = nlohmann::json::parse(state.materialSurfaceDraft_);
                    if (draft.contains(profile) && draft.at(profile).is_object()) {
                        const auto version = candidate.surface.contains(profile) ?
                            candidate.surface.at(profile).value("schemaVersion", 2) : 2;
                        draft.at(profile)["schemaVersion"] = version;
                    }
                    candidate.surface = std::move(draft);
                    candidate.textures = state.materialImagesDraft_;
                    const auto graph=MaterialGraphModel::fromMaterial(candidate);
                    const auto applied=session_->edit("material.graph",{{"asset",state.materialAsset_},{"graph",graph.encode()}});
                    if(applied)state.materialDraftError_.clear();
                }catch(const std::exception& error){state.materialDraftError_=error.what();}
            }observeWidget("material.surface.apply");ImGui::SameLine();
            if(ui::button(ui::tr("重新读取画像")))resetDraft();observeWidget("material.surface.reload");
            if(!state.materialDraftError_.empty())ImGui::TextWrapped("%s",state.materialDraftError_.c_str());
        }
        const bool parameterOverride=materialDocument.value("mode",std::string())=="parameters";
        if(parameterOverride)ImGui::TextWrapped(ui::tr("勾选需要覆盖的参数。其余参数和特殊效果继承源材质。"));
        for(const auto& field:assetPanel_->presentation.materialSnapshot_.at("type").items()){
            const auto& specification=field.value();const auto& parameters=materialDocument.at("parameters");
            if(parameterOverride){
                bool enabled=parameters.contains(field.key());
                if(ImGui::Checkbox((std::string(ui::tr("覆盖"))+"###override-"+field.key()).c_str(),&enabled))
                    session_->edit("material.field",{{"asset",assetPanel_->presentation.materialAsset_},{"field",field.key()},{"value",enabled?specification.at("default"):nlohmann::json(nullptr)}});
                observeWidget("material.override."+field.key());ImGui::SameLine();
                if(!parameters.contains(field.key())){ImGui::Text("%s (%s)",ui::tr(field.key().c_str()),ui::tr("继承"));continue;}
            }
            const auto value=parameters.at(field.key());const auto kind=specification.at("type").get<std::string>();
            nlohmann::json next=value;bool changed=false;
            if(kind=="color"){auto color=value.get<std::array<float,4>>();changed=ImGui::ColorEdit4(ui::tr(field.key().c_str()),color.data());next=color;}
            else if(kind=="boolean"){auto boolean=value.get<bool>();changed=ImGui::Checkbox(ui::tr(field.key().c_str()),&boolean);next=boolean;}
            else {float number=value.get<float>();changed=ImGui::SliderFloat(ui::tr(field.key().c_str()),&number,specification.at("min").get<float>(),specification.at("max").get<float>());next=number;}
            observeWidget("material.field."+field.key());
            if(changed)session_->edit("material.field",{{"asset",assetPanel_->presentation.materialAsset_},{"field",field.key()},{"value",next}});
        }
        for(const auto& slot:assetPanel_->presentation.materialSnapshot_.at("textures").items()){
            const auto& document=assetPanel_->presentation.materialSnapshot_.at("document");const auto current=document.at("textures").contains(slot.key())?document.at("textures").at(slot.key()).at("asset").get<std::string>():std::string();
            const auto emptyLabel=ui::tr(parameterOverride?"继承":"None");
            if(ImGui::BeginCombo((std::string(ui::tr(slot.key().c_str()))+" "+ui::tr("texture")+"###"+slot.key()+"-texture").c_str(),current.empty()?emptyLabel:label(current).c_str())){
                if(ImGui::Selectable(emptyLabel,current.empty()))session_->edit("material.field",{{"asset",assetPanel_->presentation.materialAsset_},{"field","textures."+slot.key()},{"value",nullptr}});
                for(const auto& [id,record]:session_->context().assets().records())if(assetTypeRegistry().matches(record.path,{"image"})){
                    if(ImGui::Selectable(record.virtualPath.c_str(),current==id))session_->edit("material.field",{{"asset",assetPanel_->presentation.materialAsset_},{"field","textures."+slot.key()},{"value",{{"asset",id},{"usage",slot.value()}}}});
                    observeWidget("material.texture."+slot.key()+"."+id);
                }ImGui::EndCombo();
            }observeWidget("material.texture."+slot.key());
        }
        ImGui::TextWrapped(ui::tr("参数修改保存到材质资源；场景材质槽分配支持撤销。"));
        for(const auto& error:session_->feedback().report())if(error.at("source").get<std::string>().rfind("material.",0)==0)ImGui::TextWrapped("%s",error.at("message").get<std::string>().c_str());
    }
    ImGui::EndChild();
    if(assetPanel_->presentation.materialSnapshot_.contains("document")){
        const auto& state = assetPanel_->presentation;
        const bool canUndo = state.materialSnapshot_.at("canUndo").get<bool>();
        const bool canRedo = state.materialSnapshot_.at("canRedo").get<bool>();
        if (ui::button(ui::tr("撤销材质"), {ui::ButtonVariant::Default, false, !canUndo}))
            session_->edit("material.undo", {{"asset", state.materialAsset_}});
        observeWidget("material.undo");
        ui::disabledHint(!canUndo, ui::tr("此材质没有可撤销的修改。"));
        ImGui::SameLine();
        if (ui::button(ui::tr("重做材质"), {ui::ButtonVariant::Default, false, !canRedo}))
            session_->edit("material.redo", {{"asset", state.materialAsset_}});
        observeWidget("material.redo");
        ui::disabledHint(!canRedo, ui::tr("此材质没有可重做的修改。"));
        ImGui::SameLine();
    }
    if(ui::button(ui::tr("Close material"))){assetPanel_->presentation.materialAsset_.clear();assetPanel_->presentation.materialSnapshot_=nullptr;ImGui::CloseCurrentPopup();}observeWidget("material.close");ImGui::EndPopup();
}
void ImGuiEditorLayer::drawMaterialSlots(const SceneNode& node){
    if (!context_->isProject()) return;
    const auto& indices = context_->selectedNodes();
    if (indices.size() <= 1 && node.resourceId.empty()) return;
    const auto& nodes = context_->scene().nodes;
    const auto* blocked = session_->playing() || session_->building() ? ui::tr("请先停止预览或等待构建完成。") :
        indices.size() > 256 ? ui::tr("一次最多可为 256 个对象分配材质。") :
        std::any_of(indices.begin(), indices.end(), [&](auto index) { return nodes.at(index).resourceId.empty(); }) ?
            ui::tr("选择中含有无模型的对象，请只选择带材质槽的模型。") : nullptr;
    ImGui::BeginDisabled(blocked != nullptr);
    const bool open = ImGui::CollapsingHeader(ui::tr(blocked ? "材质槽###blocked-slots" : "材质槽"));
    observeWidget("material.slots-header");
    if (ui::disabledHint(blocked != nullptr, blocked)) observeWidget("hint.inspector.material");
    ImGui::EndDisabled();
    if (!open || blocked) return;
    const auto result=session_->edit("material.slots",{{"node",node.id}});if(!result)return;
    // Each distinct model contributes its slot IDs once. Identical instances can have different overrides.
    std::set<std::string> models{node.resourceId};
    std::map<std::string, std::size_t> otherModels;
    for (auto index : indices) {
        const auto& target = nodes.at(index);
        if (!models.insert(target.resourceId).second) continue;
        const auto other = session_->edit("material.slots", {{"node", target.id}});
        if (!other) return;
        for (const auto& slot : other.value.at("slots")) ++otherModels[slot.at("id").get<std::string>()];
    }
    const auto label=[&](const std::string& id){const auto& records=session_->context().assets().records();const auto found=records.find(id);return found==records.end()?std::string(ui::tr("缺失引用")):found->second.virtualPath;};
    for(const auto& slot:result.value.at("slots")){
        const auto id=slot.at("id").get<std::string>();ImGui::PushID(id.c_str());const auto assigned=slot.at("override").is_null()?std::string():slot.at("override").get<std::string>();
        const bool shared = models.size() == 1 || otherModels[id] + 1 == models.size();
        const auto* incompatible = ui::tr("所选模型没有共同的材质槽，请只选择包含此槽的模型。");
        const bool mixed = std::any_of(indices.begin(), indices.end(), [&](auto index) {
            const auto& overrides = nodes.at(index).materialSlots;
            const auto found = overrides.find(id);
            return found == overrides.end() ? !assigned.empty() : assigned != found->second;
        });
        const auto preview = mixed ? std::string(ui::tr("混合值")) : assigned.empty() ?
            std::string(ui::tr("源材质")) : label(assigned);
        ImGui::BeginDisabled(!shared);
        if(ImGui::BeginCombo(slot.at("name").get<std::string>().c_str(),preview.c_str())){
            for(const auto& [uuid,record]:session_->context().assets().records())if(assetTypeRegistry().matches(record.path,{"material"})){
                if(ImGui::Selectable(record.virtualPath.c_str(),!mixed&&uuid==assigned))session_->edit("material.assign",{{"nodes",session_->selection().selected()},{"slotId",id},{"material",uuid}});
                observeWidget("material.assign."+id+"."+uuid);
            }ImGui::EndCombo();
        }observeWidget("material.slot."+id);
        ui::disabledHint(!shared, incompatible);
        if(shared && ImGui::BeginDragDropTarget()){if(const auto* payload=ImGui::AcceptDragDropPayload("AZURE_RESOURCE"))session_->edit("material.assign",{{"nodes",session_->selection().selected()},{"slotId",id},{"material",std::string(static_cast<const char*>(payload->Data))}});ImGui::EndDragDropTarget();}
        const bool hasOverride = mixed || !assigned.empty();
        if (hasOverride) {
            if(ui::button(ui::tr("编辑材质"), {ui::ButtonVariant::Default, false, mixed}))openMaterialAsset(assigned);
            observeWidget("material.open."+id);
            ui::disabledHint(!shared || mixed, shared ? ui::tr("此槽引用了不同的材质，请只选择一个对象进行编辑。") : incompatible);
            ui::nextToolbarItem(ui::buttonWidth(ui::tr("Reset slot")));
        }
        if(ui::button(ui::tr("Reset slot"),{ui::ButtonVariant::Default,false,!hasOverride}))session_->edit("material.reset-slot",{{"nodes",session_->selection().selected()},{"slotId",id}});
        observeWidget("material.reset."+id);
        ui::disabledHint(!shared || !hasOverride, shared ? ui::tr("此槽已使用源材质，无需重置。") : incompatible);
        ImGui::EndDisabled();
        if(!slot.at("stable").get<bool>())ImGui::TextWrapped(ui::tr("模型材质槽名称重复或缺失。可在源模型中设置 azureSlotId，保持重新导入时的对应关系。"));
        ImGui::PopID();
    }
    for(const auto& diagnostic:result.value.at("diagnostics")){
        const auto id = diagnostic.at("slot").get<std::string>();
        ImGui::TextWrapped("%s", ui::tr("源材质槽缺失"));
        const auto observe = [this](const auto& key) { observeWidget(key); };
        ui::advancedInfo("slot.advanced." + id, observe, [&] {
            ui::readOnlyInfo(ui::tr("材质槽标识"), id, "slot.copy." + id, observe,
                             [this](const auto& value) { notifications_.copyId(value); });
        });
        const bool multiple = indices.size() > 1;
        if (ui::button((std::string(ui::tr("清除缺失材质槽")) + "##" + id).c_str(),
                       {ui::ButtonVariant::Default, false, multiple}))
            session_->edit("material.reset-slot", {{"nodes", session_->selection().selected()}, {"slotId", id}});
        ui::disabledHint(multiple, ui::tr("缺失的材质槽需要逐个对象清除。"));
    }
}
}
#endif
