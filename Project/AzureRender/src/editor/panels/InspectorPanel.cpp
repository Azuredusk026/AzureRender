#include "ui/localization/Localization.hpp"
#include "editor/properties/PropertyWidgets.hpp"
#include "CorePanels.hpp"
#include "editor/shell/AssetEditorActions.hpp"
#include "editor/shell/CreationMenus.hpp"
#include "editor/PanelContext.hpp"
#include "ui/Widgets.hpp"
#include "ui/Icons.hpp"
#include "ui/AdvancedInfo.hpp"
#include "ui/UiScopes.hpp"
#include "reflection/Registry.hpp"
#include "runtime/ComponentRegistry.hpp"
#include "runtime/AssetTypeRegistry.hpp"
#include "editor/properties/ObjectReferences.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#ifdef AZURERENDER_HAS_IMGUI
#include <imgui.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
namespace azurerender {
namespace {
void drawComponentChoices(const studio::ComponentGroup& group, CorePanelServices& services,
                          bool filtering, std::string& selected, const std::string& prefix = {}) {
    for (const auto& option : group.choices) {
        ImGui::BeginDisabled(option.unavailable != nullptr);
        if (ImGui::Selectable((option.label + "###" + option.type).c_str())) selected = option.type;
        services.observe("component.add." + option.type);
        ImGui::EndDisabled();
        ui::disabledHint(option.unavailable != nullptr, ui::tr(option.unavailable));
    }
    for (const auto& [category, child] : group.children) {
        const auto path = prefix + category;
        const auto* label = ui::tr(category.c_str());
        if (prefix.empty() || filtering) {
            ImGui::TextDisabled("%s", label);
        } else {
            const bool open = ImGui::CollapsingHeader((std::string(label) + "###" + path).c_str());
            services.observe("component.category." + path);
            if (!open) continue;
        }
        if (!prefix.empty()) ImGui::Indent();
        drawComponentChoices(child, services, filtering, selected, path + "/");
        if (!prefix.empty()) ImGui::Unindent();
    }
}

void componentEditorButton(CorePanelServices& services, const AssetEditorDescriptor& editor, const std::string& node,
                           const char* blocked) {
    if (!blocked && !services.session.edits().registry().find(editor.openOperation))
        blocked = ui::tr("Editor operation unavailable");
    std::string caption;
    if (editor.openButtonLabel.empty()) {
        caption = ui::tr("Open in %s");
        const auto placeholder = caption.find("%s");
        if (placeholder != std::string::npos)
            caption.replace(placeholder, 2, ui::tr(editor.label.c_str()));
    } else {
        caption = ui::tr(editor.openButtonLabel.c_str());
    }
    if (ui::button((caption + "###open-editor").c_str(),
                   {ui::ButtonVariant::Default, false, blocked != nullptr, {}, {-1, 0}}))
        asset_editor::openComponent(services, editor, node);
    services.observe("component.open." + editor.componentType);
    ui::disabledHint(blocked != nullptr, blocked);
}

void cardDivider(const ui::ThemeTokens& theme) {
    ui::ScopedStyle line;
    line.color(ImGuiCol_Separator, theme.divider);
    ImGui::Separator();
}

void cardSpacing(const ui::UiMetrics& metrics) {
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + metrics.componentGap - ImGui::GetStyle().ItemSpacing.y);
}

bool beginCardBody(const ui::UiMetrics& metrics) {
    // A single stretch column gives both sides the same inset, including buttons
    // using negative widths. The Inspector remains the only vertical scroll owner.
    ui::ScopedStyle inset;
    inset.variable(ImGuiStyleVar_CellPadding, {metrics.componentInset, 0});
    constexpr auto flags = ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_PadOuterX |
                           ImGuiTableFlags_SizingStretchSame;
    if (!ImGui::BeginTable("##card", 1, flags)) return false;
    ImGui::TableNextColumn();
    return true;
}

void drawReferenceOptions(const PanelDocumentView& view, const reflection::Property& field,
                          const std::string& fieldId, bool mixed, PropertyEditEvent& event,
                          InspectorPanelState& presentation, CorePanelServices& services) {
    auto& filter = presentation.referenceFilter_;
    const bool opening = ImGui::IsWindowAppearing();
    if (opening) filter.Clear();
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        ImGui::CloseCurrentPopup();
        return;
    }
    if (opening || presentation.focusReferenceSearch_) ImGui::SetKeyboardFocusHere();
    presentation.focusReferenceSearch_ = false;
    const auto* clear = ui::tr("清除搜索");
    const float clearWidth = ui::buttonWidth(clear);
    const bool showClear = filter.IsActive();
    const float width = showClear ?
        std::max(1.F, ImGui::GetContentRegionAvail().x - clearWidth - ImGui::GetStyle().ItemSpacing.x) : -1.F;
    ui::searchField("##Reference search", ui::tr("搜索兼容引用"), filter, width);
    services.observe("reference.search." + fieldId);
    if (showClear && filter.IsActive()) {
        ImGui::SameLine();
        if (ui::button(clear)) {
            filter.Clear();
            presentation.focusReferenceSearch_ = true;
        }
        services.observe("reference.clear-search." + fieldId);
    }
    bool hasMatches = false;
    const auto choice = [&](const std::string& label, const std::string& id, const std::string& key) {
        hasMatches = true;
        ui::ScopedId scope(id.c_str());
        if (ImGui::Selectable(label.c_str(), !mixed && event.value == id)) {
            event.value = id;
            event.changed = event.ended = true;
        }
        services.observe("reference.option." + fieldId + "." + key);
    };
    if (field.reference == "node") {
        for (const auto& node : view.scene().nodes) {
            const auto terms = node.name + " " + node.id;
            if (filter.PassFilter(terms.c_str())) choice(node.name, node.id, node.id);
        }
    } else if (field.reference == "asset" && view.isProject()) {
        for (const auto& [id, record] : view.assets().records()) {
            if (assetTypeRegistry().matches(record.path, field.assetTypes) && filter.PassFilter(record.virtualPath.c_str()))
                choice(record.virtualPath, id, record.virtualPath);
        }
    }
    if (!hasMatches) {
        ui::statusText(ui::tr(filter.IsActive() ? "没有匹配的引用" : "没有兼容的引用"), ui::StatusKind::Neutral);
        services.observe("reference.no-matches." + fieldId);
    }
}

// Keep the combo, picker, reveal, clear and optional identity action in one column.
struct ReferenceActions {
    float gap, size;
    explicit ReferenceActions(float dpi, bool hasInfo) {
        const float available = ImGui::GetContentRegionAvail().x;
        gap = std::round(2 * dpi);
        size = std::max(1.F, std::min(ImGui::GetFrameHeight(), std::floor(available * .115F)));
        ImGui::SetNextItemWidth(std::max(1.F, available - (hasInfo ? 4 : 3) * (size + gap)));
    }

    std::string preview(const std::string& caption, bool unassigned) const {
        const float room = ImGui::CalcItemWidth() - ImGui::GetFrameHeight() - ImGui::GetStyle().FramePadding.x - gap;
        if (ImGui::CalcTextSize(caption.c_str()).x <= room) return caption;
        if (unassigned && ImGui::CalcTextSize(ui::tr("None")).x <= room) return ui::tr("None");
        // Preserve a complete UTF-8 prefix to the left of the combo arrow.
        const float prefix = room - ImGui::CalcTextSize("…").x;
        if (prefix < 0) return {};
        const char* end = nullptr;
        ImGui::GetFont()->CalcTextSizeA(ImGui::GetFontSize(), prefix, 0, caption.c_str(), nullptr, &end);
        return std::string(caption.c_str(), end) + "…";
    }

    bool button(const char* id, const char* hint, std::optional<ui::Icon> icon,
                bool disabled = false, bool selected = false) const {
        ImGui::SameLine(0, gap);
        ui::ScopedId scope(id);
        ui::ScopedDisabled blocked(disabled);
        const bool pressed = ui::button("##action", {ui::ButtonVariant::Toolbar, selected, false, hint,
                                                       {size, ImGui::GetFrameHeight()}});
        const auto a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        const float extent = std::round(size * .62F);
        const ImVec2 p{std::floor((a.x + b.x - extent) * .5F), std::floor((a.y + b.y - extent) * .5F)};
        const auto t = ui::ThemeTokens::dark();
        const auto ink = ImGui::GetColorU32(selected ? t.selectedText : ImGui::IsItemHovered() ? t.text : t.muted);
        if (icon) ui::drawIcon(*icon, p, extent, ink);
        else {
            const float pad = extent * .20F;
            ImGui::GetWindowDrawList()->AddLine({p.x + pad, p.y + pad},
                                                {p.x + extent - pad, p.y + extent - pad}, ink);
            ImGui::GetWindowDrawList()->AddLine({p.x + pad, p.y + extent - pad},
                                                {p.x + extent - pad, p.y + pad}, ink);
        }
        return pressed;
    }
};
} // namespace

#ifndef IMGUI_HAS_DOCK
namespace {
void setFallbackPanelRect(float x,float y,float width,float height) {
    const auto display=ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos({display.x*x,display.y*y},ImGuiCond_Always);
    ImGui::SetNextWindowSize({display.x*width,display.y*height},ImGuiCond_Always);
}
}
#endif
void InspectorPanel::draw(PanelContext& panelContext) {
    const auto& view=panelContext.view();
#ifndef IMGUI_HAS_DOCK
    setFallbackPanelRect(0.76F, 0.0F, 0.24F, 0.72F);
#endif
    const auto metrics = ui::UiMetrics::fromScale(services_.dpi);
    const auto theme = ui::ThemeTokens::dark();
    ui::pushBoldFont();
    const bool panelVisible = ImGui::Begin(ui::tr("Inspector###inspector"),services_.workspace.open("inspector"));
    ui::popBoldFont();
    if (!panelVisible) { ImGui::End(); return; }
    // On a narrow dock the viewport has already reserved its minimum extent.
    // Fit text to the remaining columns while keeping the original hit heights.
    const float available = ImGui::GetContentRegionAvail().x;
    const float bodyWidth = available - 2 * metrics.componentInset;
    const float minScale = std::min(1.F, 12.F / ImGui::GetFontSize());
    const float bodyScale = std::clamp(bodyWidth / (180 * metrics.scale), minScale, 1.F);
    const float titleScale = std::clamp(available / (168 * metrics.scale), bodyScale, 1.F);
    if (bodyScale < 1) ImGui::PushFont(nullptr, 14 * bodyScale);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {metrics.padding, (metrics.controlHeight - ImGui::GetFontSize()) * .5F});
    auto& filter=presentation.propertyFilter_;
    const auto* clearSearch=ui::tr("清除搜索");
    const auto clearWidth=ui::buttonWidth(clearSearch);
    const auto searchWidth=filter.IsActive()
        ?std::max(1.F,ImGui::GetContentRegionAvail().x-clearWidth-ImGui::GetStyle().ItemSpacing.x)
        :-1.F;
    ui::searchField("##Property filter",ui::tr("搜索组件或属性"),filter,searchWidth);
    services_.observe("inspector.search");
    if(filter.IsActive()){
        ui::nextToolbarItem(clearWidth);
        if(ui::button(clearSearch))filter.Clear();
        services_.observe("inspector.clear-search");
    }
    const bool searching=filter.IsActive();
    const auto owners = panelContext.selection().selected();
    const bool multiple = owners.size() > 1;
    const bool locked = services_.session.playing() || services_.session.building();
    const auto* lockReason = ui::tr("请先停止预览或等待构建完成。");
    const auto singleOnly = [&](const char* reason) {
        return ui::disabledHint(locked || multiple, locked ? lockReason : reason);
    };
    if (locked) ui::statusText(ui::tr("当前会话保护文档写入"), ui::StatusKind::Warning);
    const auto selected=view.selectedNode()?std::optional<SceneNode>(*view.selectedNode()):std::nullopt;
    if (selected) {
        ui::pushBoldFont(16 * titleScale);
        ui::sectionHeading(ui::tr("对象属性"));
        ui::popBoldFont();
        ui::ScopedStyle details;
        details.variable(ImGuiStyleVar_FrameBorderSize, 0.F)
               .color(ImGuiCol_Header, theme.surface)
               .color(ImGuiCol_Text, theme.muted);
        if (!multiple) ui::advancedInfo("inspector.advanced", services_.observe, [&] {
            const auto info = [&](const char* label, const std::string& value, const std::string& copy) {
                ui::readOnlyInfo(label, value, copy, services_.observe, services_.copyId);
            };
            info(ui::tr("对象标识"), selected->id, "inspector.copy-id");
            info(ui::tr("场景标识"), view.scene().sceneId, "inspector.copy-scene-id");
            info(ui::tr("预制体内对象标识（只读）"), selected->instanceOf, "inspector.copy-source-id");
            if (view.isProject()) {
                if (services_.session.context().scenePath().extension() == ".azurelevel") {
                    if (presentation.metadataDocument_ != view.documentId()) {
                        const auto level = view.levelDocument();
                        presentation.levelSchema_ = level.contains("schemaVersion") ?
                            level.at("schemaVersion").dump() : std::string();
                        presentation.metadataDocument_ = view.documentId();
                    }
                    info(ui::tr("关卡格式版本"), presentation.levelSchema_, "inspector.copy-version");
                }
                for (const auto& link : objectReferences(services_.session.context(), *selected)) {
                    const auto& identity = link.at("id").get_ref<const std::string&>();
                    info(ui::tr(link.at("label").get_ref<const std::string&>().c_str()), identity, "reference.object-copy." + identity);
                }
            }
        });
    }
    ImGui::BeginDisabled(locked);
    if (selected && beginCardBody(metrics)) {
        const auto* node=&*selected;
        ImGui::BeginDisabled(multiple);
        ui::propertyLabel(ui::tr("名称"), metrics);
        auto name=node->name;
        if(ui::inputText("##name",name))services_.session.edit("node.rename",{{"value",name}},"details-name");
        if(ImGui::IsItemDeactivatedAfterEdit())services_.session.edit("history.end-edit");
        services_.observe("name");
        if (singleOnly(ui::tr("名称只能逐个修改，请只选择一个对象。"))) services_.observe("hint.inspector.name");
        ImGui::EndDisabled();
        if(!view.componentData(node->id,"azure.camera").is_null()){
            if(ui::button(ui::tr("查看相机视角"), {ui::ButtonVariant::Default, false, false, {}, {-1, 0}}))
                services_.session.edit("viewport.camera-preview",{{"node",node->id}});
            services_.observe("camera.preview");
            ui::disabledHint(locked, lockReason);
        }
        services_.physics(*node);
        ImGui::BeginDisabled(multiple);
        if(view.isProject())for(const auto& link:objectReferences(services_.session.context(),*node)){
            const auto& label = link.at("label").get_ref<const std::string&>();
            ImGui::PushID(label.c_str());
            ui::propertyLabel(ui::tr(label.c_str()), metrics);
            const auto& identity=link.at("id").get_ref<const std::string&>();
            const auto& path=link.at("path").get_ref<const std::string&>();
            const auto name=path.empty()?ui::tr("缺失引用"):std::filesystem::u8path(path).filename().u8string();
            const auto hint = std::string(ui::tr("定位资源")) + "\n" + path;
            if (ui::button((name + "###locate").c_str(),
                           {ui::ButtonVariant::Default, false, !link.at("valid").get<bool>(), hint, {-1, 0}}))
                services_.session.edit("reference.reveal",{{"kind","asset"},{"id",identity}});
            services_.observe("reference.object-asset."+identity);
            if (!singleOnly(ui::tr("请只选择一个对象，再定位其来源资源。")))
                ui::disabledHint(!link.at("valid").get<bool>(), ui::tr("来源资产类型不兼容或文件缺失"));
            const auto& message = link.at("message").get_ref<const std::string&>();
            if (!message.empty()) ui::resultMessage(ui::tr(message.c_str()), true);
            ImGui::PopID();
        }
        ImGui::EndDisabled();
        ImGui::EndTable();
        cardSpacing(metrics);
    }
    if(owners.empty())ui::emptyState(ui::tr("未选择对象"),ui::tr("从层级或场景视口选择对象后编辑属性。"));
    else {
        if(owners.size()>1)ui::statusText((std::to_string(owners.size())+ui::tr(" 个对象 · 共享组件")).c_str(),ui::StatusKind::Info);
        std::vector<std::string> types{"azure.transform", "azure.renderable"};
        if(view.isProject()) {
            for(const auto& [type,descriptor]:runtimeComponentRegistry().metadata().types()) {
                (void)descriptor;if(type!="azure.transform"&&type!="azure.renderable")types.push_back(type);
            }
        }
        bool hasMatches=false;
        for(const auto& type:types) {
            const auto fields = PropertyEditorRegistry::selection(view, owners, type);
            const auto* editor = services_.session.assetEditors().forComponent(type);
            // A plugin may provide the entire editor for a component with no public fields.
            if (fields.empty() && (!editor || std::any_of(owners.begin(), owners.end(),
                    [&](const auto& owner) { return view.componentData(owner, type).is_null(); }))) continue;
            const auto description=runtimeComponentRegistry().describe(type);
            const auto& label=description.at("label").get_ref<const std::string&>();
            const bool renderer = type == "azure.renderable";
            std::vector<const reflection::Property*> visibleFields;
            const auto componentTerms = searching ? type + " " + studio::componentTerms(label) : std::string();
            for(const auto& field:runtimeComponentRegistry().metadata().type(type).properties){
                // The scene supplies the primitive index. Only visibility is authored here.
                if(!field.toolVisible || (renderer && field.name != "visible"))continue;
                if(searching){
                    const auto terms=componentTerms+" "+field.name+" "+studio::componentTerms(field.label);
                    if(!filter.PassFilter(terms.c_str()))continue;
                }
                visibleFields.push_back(&field);
            }
            if (visibleFields.empty() && (!editor || (searching && !filter.PassFilter(componentTerms.c_str())))) continue;
            hasMatches=true;
            ImGui::PushID(type.c_str());
            cardDivider(theme);
            const auto headerFlags = searching ? ImGuiTreeNodeFlags_Leaf :
                type == "azure.transform" || renderer || editor ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None;
            const auto heading = std::string(ui::tr(label.c_str())) + "###component";
            ui::pushBoldFont(14 * titleScale);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.F);
            const bool open=ImGui::CollapsingHeader(heading.c_str(),headerFlags);
            ImGui::PopStyleVar();
            ui::popBoldFont();
            services_.observe("component."+type);
            ui::disabledHint(locked, lockReason);
            if(ImGui::BeginPopupContextItem(ui::tr("Component actions"))) {
                const bool removable = description.at("removable").get<bool>();
                if (ImGui::MenuItem(ui::tr("Remove Component"), nullptr, false, removable && !multiple))
                    services_.session.edit("component.remove", {{"type", type}});
                if (!singleOnly(ui::tr("请只选择一个对象，再移除组件。")))
                    ui::disabledHint(!removable, ui::tr("对象需要此组件，无法移除。"));
                services_.observe("component.remove."+type);ImGui::EndPopup();
            }
            if (!open || !beginCardBody(metrics)) {
                cardSpacing(metrics);
                ImGui::PopID();
                continue;
            }
            if (editor) componentEditorButton(services_, *editor, owners.front(), locked ? lockReason :
                multiple ? ui::tr("Select a single GameObject to open the editor.") : nullptr);
            if (renderer && selected) {
                ImGui::BeginDisabled(multiple);
                bool visible = selected->visible;
                ui::propertyLabel(ui::tr("可见"), metrics);
                if (ui::checkbox("##visible", &visible))
                    services_.session.edit("node.visible", {{"value", visible}});
                services_.observe("inspector.visible");
                singleOnly(ui::tr("请只选择一个对象，再修改可见性。"));
                ImGui::EndDisabled();
                services_.materialSlots(*selected);
            } else for(const auto* property:visibleFields) {
                const auto& field=*property;
                ImGui::PushID(field.name.c_str());
                const auto& state = fields.at(field.name);
                const bool readOnly = !state.at("editable").get<bool>();
                const bool disabled = locked || readOnly;
                const auto* reason = locked ? lockReason : field.readOnly ? ui::tr("只读属性") : ui::tr("此属性仅支持单个对象");
                ImGui::BeginDisabled(readOnly);
                PropertyEditEvent event;event.value=state.at("value");
                const auto fieldId = type + "." + field.name;
                const auto fieldActions = [&] {
                    services_.observe("field." + fieldId);
                    if (disabled) {
                        ui::disabledHint(true, reason);
                        return;
                    }
                    // Vectors own a per-axis menu, including the whole-field reset.
                    if (field.kind == reflection::Kind::Vector3 && !field.directionAngles) return;
                    if (ImGui::IsItemHovered() && !field.tooltip.empty())
                        ImGui::SetTooltip("%s", ui::tr(field.tooltip.c_str()));
                    if (ImGui::BeginPopupContextItem("##field-actions")) {
                        if (ImGui::MenuItem(ui::tr("重置字段")))
                            services_.session.edit("component.batch-field",
                                {{"nodes", owners}, {"type", type}, {"field", field.name}, {"reset", true}});
                        services_.observe("field.reset." + fieldId);
                        ImGui::EndPopup();
                    }
                };
                if(field.reference.empty()) {
                    event=ui::propertyEditor(field,state,runtimeComponentRegistry().defaults(type).at("data").at(field.name),services_.dpi,[&](const auto& id){
                        const auto split=id.rfind(field.name);services_.observe(id.substr(0,split)+type+"."+id.substr(split));
                        ui::disabledHint(disabled, reason);
                    });
                    fieldActions();
                }else {
                    ui::propertyLabel(ui::tr(field.label.c_str()), metrics);
                    const auto reference=event.value.get<std::string>();
                    std::string caption;
                    if(field.reference=="node"){
                        const auto& nodes=view.scene().nodes;
                        const auto item=std::find_if(nodes.begin(),nodes.end(),[&](const auto& node){return node.id==reference;});
                        if(item!=nodes.end())caption=item->name;
                    }else if(view.isProject()){
                        const auto& records=view.assets().records();
                        const auto item=records.find(reference);
                        if(item!=records.end())caption=item->second.virtualPath;
                        else if(reference.find(":/")!=std::string::npos)caption=reference;
                    }
                    if(caption.empty())caption=ui::tr(reference.empty()?"选择引用":"缺失引用");
                    const bool mixed=state.at("mixed").get<bool>();
                    const bool noTarget = mixed || reference.empty();
                    const ReferenceActions actions(services_.dpi, !noTarget);
                    const auto display = field.reference == "asset" && !noTarget ?
                        std::filesystem::u8path(caption).filename().u8string() : caption;
                    const auto preview = actions.preview(mixed ? ui::tr("Mixed") : display, !mixed && noTarget);
                    {
                        ui::FieldFrame frame;
                        ImGui::SetNextWindowSizeConstraints({240 * services_.dpi, 0},
                            {FLT_MAX, ImGui::GetTextLineHeightWithSpacing() * 12});
                        frame.popupOpen = ImGui::BeginCombo("##value", preview.c_str());
                        if (frame.popupOpen) {
                            drawReferenceOptions(view, field, fieldId, mixed, event, presentation, services_);
                            ImGui::EndCombo();
                        }
                    }
                    services_.observe("reference.combo." + fieldId);
                    fieldActions();
                    if (!mixed && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
                        ImGui::SetTooltip("%s", caption.c_str());
                    if(!disabled && ImGui::BeginDragDropTarget()) {
                        const auto* payload=ImGui::AcceptDragDropPayload(field.reference=="node"?"AZURE_NODE":"AZURE_RESOURCE");
                        if(payload){event.value=std::string(static_cast<const char*>(payload->Data));event.changed=true;event.ended=true;}ImGui::EndDragDropTarget();
                    }
                    const auto& request = services_.session.references().request();
                    const bool picking = request && request->version.documentId == view.documentId() &&
                        request->owners == owners && request->type == type && request->field == field.name;
                    const auto* pickLabel = ui::tr(picking ? "取消选取" : "选取");
                    if (actions.button("pick", pickLabel, ui::Icon::Select, false, picking)) {
                        if (picking) services_.session.edit("reference.cancel");
                        else services_.session.edit("reference.begin", {{"nodes", owners}, {"type", type}, {"field", field.name}});
                    }
                    services_.observe("reference.pick." + fieldId);
                    if (picking) services_.observe("reference.active." + fieldId);
                    if (!ui::disabledHint(disabled, reason) && picking && ImGui::IsItemHovered())
                        ImGui::SetTooltip("%s", ui::tr("从层级、视口或资源面板选择兼容引用；Esc 取消。"));
                    if (actions.button("reveal", ui::tr("定位"), ui::Icon::Search, noTarget))
                        services_.session.edit("reference.reveal", {{"kind", field.reference}, {"id", reference}});
                    services_.observe("reference.reveal." + fieldId);
                    ui::disabledHint(disabled || noTarget, disabled ? reason : mixed ?
                        ui::tr("所选对象引用不同，请只选择一个对象定位。") : ui::tr("请先选择引用，再定位目标。"));
                    const bool required = field.referenceDefault == "selected-node";
                    const bool cannotClear = required || (!mixed && reference.empty());
                    if (actions.button("clear", ui::tr("清空"), std::nullopt, cannotClear)) {
                        event.value = "";
                        event.changed = event.ended = true;
                    }
                    services_.observe("reference.clear." + fieldId);
                    ui::disabledHint(disabled || cannotClear, disabled ? reason : required ?
                        ui::tr("此字段必须引用节点。重置字段可恢复为对象自身。") : ui::tr("当前引用已为空。"));
                    if (!noTarget) {
                        if (actions.button("info", ui::tr("高级信息"), ui::Icon::Info))
                            ImGui::OpenPopup("##reference-info");
                        services_.observe("reference.advanced." + fieldId);
                        if (ImGui::BeginPopup("##reference-info")) {
                            ui::readOnlyInfo(ui::tr(field.reference == "node" ? "对象标识" : "资源标识"),
                                reference, "reference.copy." + fieldId, services_.observe, services_.copyId);
                            ImGui::EndPopup();
                        }
                    }
                }
                ImGui::EndDisabled();
                if(event.cancelled)services_.session.edit("history.cancel-edit");
                else if(event.changed) {
                    nlohmann::json args={{"nodes",owners},{"type",type},{"field",field.name},{"value",event.value}};
                    if(event.axis)args["axis"]=*event.axis;
                    services_.session.edit("component.batch-field",args,"property:"+type+":"+field.name);
                }
                if(event.ended&&!event.cancelled)services_.session.edit("history.end-edit");
                for(const auto& error:services_.session.feedback().report())if(error.at("source")=="component.batch-field"&&error.at("message").get<std::string>().find(field.name)!=std::string::npos)ui::resultMessage(error.at("message").get<std::string>(),true);
                ImGui::PopID();
            }
            ImGui::EndTable();
            cardSpacing(metrics);
            ImGui::PopID();
        }
        if(searching&&!hasMatches){
            ui::statusText(ui::tr("没有匹配的组件或属性"),ui::StatusKind::Neutral);
            services_.observe("inspector.no-matches");
        }
        const float column = ImGui::GetContentRegionAvail().x;
        const float buttonWidth = std::floor(column * .76F);
        const float buttonX = ImGui::GetCursorPosX() + std::floor((column - buttonWidth) * .5F);
        const float breathingRoom = 12 * services_.dpi - ImGui::GetStyle().ItemSpacing.y;
        if(view.isProject()){
            cardDivider(theme);
            ImGui::BeginDisabled(owners.size()!=1);
            ImGui::SetCursorPos({buttonX, ImGui::GetCursorPosY() + breathingRoom});
            ui::pushBoldFont(14 * titleScale);
            const bool addComponent = ui::button(ui::tr("Add Component"),
                {ui::ButtonVariant::Primary, false, false, {}, {buttonWidth, 28 * services_.dpi}});
            ui::popBoldFont();
            if (addComponent) ImGui::OpenPopup("##add-component");
            services_.observe("component.add");
            if (singleOnly(ui::tr("请只选择一个对象，再添加组件。"))) services_.observe("hint.inspector.add");
            if(ImGui::BeginPopup("##add-component")){
                // The popup has its own width, independent of the split pane.
                if (bodyScale < 1) {
                    ImGui::PushFont(nullptr, 14);
                    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {metrics.padding, 4 * metrics.scale});
                }
                auto& componentFilter=presentation.componentFilter_;
                const bool opening=ImGui::IsWindowAppearing();
                if(opening)componentFilter.Clear();
                std::string add;
                if(ImGui::IsKeyPressed(ImGuiKey_Escape,false)){
                    ImGui::CloseCurrentPopup();
                }else{
                    if(opening||presentation.focusComponentSearch_)ImGui::SetKeyboardFocusHere();
                    presentation.focusComponentSearch_=false;
                    const auto* clearLabel=ui::tr("清除搜索");
                    const float clearWidth=ui::buttonWidth(clearLabel)+ImGui::GetStyle().ItemSpacing.x;
                    const float rowWidth=280.F*services_.dpi;
                    const bool showClear=componentFilter.IsActive();
                    const auto filterWidth=showClear?rowWidth-clearWidth:rowWidth;
                    ui::searchField("##Component search",ui::tr("搜索名称、类型或分类"),componentFilter,filterWidth);
                    services_.observe("component.add.search");
                    if(showClear&&componentFilter.IsActive()){
                        ImGui::SameLine();
                        if(ui::button(clearLabel)){
                            componentFilter.Clear();
                            presentation.focusComponentSearch_=true;
                        }
                        services_.observe("component.add.clear-search");
                    }
                    const auto groups = studio::componentChoices(view, owners.front(), &componentFilter);
                    if(groups.children.empty() && groups.choices.empty()){
                        ui::statusText(ui::tr(componentFilter.IsActive()?"没有匹配的组件":"没有可添加的组件"),ui::StatusKind::Neutral);
                        services_.observe("component.add.no-matches");
                    }
                    drawComponentChoices(groups, services_, componentFilter.IsActive(), add);
                }
                if (bodyScale < 1) {
                    ImGui::PopStyleVar();
                    ImGui::PopFont();
                }
                ImGui::EndPopup();
                if(!add.empty())services_.session.edit("component.add",{{"type",add}});
            }
            ImGui::EndDisabled();
        }
        if(view.isProject()&&owners.size()==1){
            const bool hasScript=!view.componentData(owners.front(),"azure.script").is_null();
            ImGui::BeginDisabled(hasScript);
            ImGui::SetCursorPos({buttonX, ImGui::GetCursorPosY() + breathingRoom});
            const auto* caption = ui::language() == ui::Language::English ? "Attach Script" : ui::tr("附加脚本");
            const auto* hint = ui::tr("也可将脚本资源拖到附加脚本按钮。");
            if (ui::button(caption, {ui::ButtonVariant::Toolbar, false, false, hint, {buttonWidth, metrics.controlHeight}}))
                ImGui::OpenPopup(ui::tr("Attach script"));
            services_.observe("script.attach-picker");
            ui::disabledHint(locked || hasScript, locked ? lockReason : ui::tr("目标已有脚本，请在脚本组件中更换引用。"));
            if(!locked && !hasScript && ImGui::BeginDragDropTarget()){
                if(const auto* payload=ImGui::AcceptDragDropPayload("AZURE_RESOURCE"))services_.session.edit("script.attach",{{"node",owners.front()},{"asset",static_cast<const char*>(payload->Data)}});
                ImGui::EndDragDropTarget();
            }
            if(ImGui::BeginPopup(ui::tr("Attach script"))){
                for(const auto* type:{"script","managed-script"})for(const auto& asset:services_.session.edit("assets.catalog",{{"type",type}}).value){
                    const auto path=asset.at("path").get<std::string>();
                    const auto extension=std::filesystem::u8path(path).extension();
                    if(extension!=".lua"&&extension!=".azscript")continue;
                    if(ImGui::Selectable(path.c_str()))services_.session.edit("script.attach",{{"node",owners.front()},{"asset",asset.at("id")}});
                    services_.observe("script.attach."+asset.at("id").get<std::string>());
                }
                if(ImGui::MenuItem(ui::tr("新建脚本…"))){services_.workspace.setVisible("scripts",true);ImGui::SetWindowFocus(ui::tr("脚本制作###scripts"));}
                ImGui::EndPopup();
            }
            ImGui::EndDisabled();
        }
        if(services_.session.references().active()) {
            ImGui::Separator();ui::statusText(ui::tr("从层级、视口或资源面板选择兼容引用；Esc 取消。"),ui::StatusKind::Info);
            if(ui::button(ui::tr("取消选取")))services_.session.edit("reference.cancel");services_.observe("reference.cancel");
            ui::disabledHint(locked, lockReason);
        }
    }
    ImGui::EndDisabled();
    ImGui::PopStyleVar();
    if (bodyScale < 1) ImGui::PopFont();
    ImGui::End();
}


}
#endif
