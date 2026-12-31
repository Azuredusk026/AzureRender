#include "ui/localization/Localization.hpp"
#include "ui/Widgets.hpp"
#include "editor/ImGuiEditorLayer.hpp"
#ifdef AZURERENDER_HAS_IMGUI
#include <imgui.h>
namespace azurerender {
void ImGuiEditorLayer::drawPhysicsAuthoring(const SceneNode& node){
    const bool locked = session_->playing() || session_->building();
    const bool multiple = context_->selectedNodes().size() > 1;
    const auto* lockReason = ui::tr("请先停止预览或等待构建完成。");
    const auto body=context_->componentData(node.id,"azure.rigid-body");
    const auto hinge=context_->componentData(node.id,"azure.hinge");
    if (!multiple && body.is_null() && hinge.is_null()) return;
    ImGui::BeginDisabled(multiple);
    const bool open = multiple ? ImGui::CollapsingHeader(ui::tr("物理编辑###physics-multiple")) :
        ImGui::CollapsingHeader(ui::tr("物理编辑"), ImGuiTreeNodeFlags_DefaultOpen);
    observeWidget("physics.header");
    if (ui::disabledHint(locked || multiple, locked ? lockReason :
            ui::tr("请只选择一个带刚体或铰链组件的对象，再编辑碰撞形状或铰链轴。")))
        observeWidget("hint.inspector.physics");
    ImGui::EndDisabled();
    if (!open || multiple) return;
    if(!body.is_null()){
        const auto shape=body.at("shape").get<std::string>();
        ImGui::TextUnformatted(ui::tr("Collision shape"));ImGui::SetNextItemWidth(-1);
        if(ImGui::BeginCombo("##physics-shape",ui::tr(shape.c_str()))){
            for(const auto* value:{"box","sphere","capsule","mesh"}){
                const bool unavailable=std::string(value)=="mesh"&&(body.at("mesh").get<std::string>().empty()||body.at("dynamic").get<bool>()||body.at("trigger").get<bool>());
                ImGui::BeginDisabled(unavailable);
                if(ImGui::Selectable(ui::tr(value),shape==value))session_->edit("component.fields",{{"type","azure.rigid-body"},{"values",{{"shape",value}}}});
                observeWidget(std::string("physics.shape.")+value);
                ui::disabledHint(unavailable, ui::tr("网格碰撞需要模型引用。请先关闭动态和触发器。"));
                ImGui::EndDisabled();
            }ImGui::EndCombo();
        }observeWidget("physics.shape");
        ui::disabledHint(locked, lockReason);
        ImGui::TextWrapped(ui::tr("Set dimensions below. Mesh requires a static nonsensor body and a model reference. Sphere uses uniform scale; capsule uses equal X/Z scale."));
    }
    if(!hinge.is_null()){
        ImGui::TextUnformatted(ui::tr("World hinge axis"));
        for(unsigned axis=0;axis<3;++axis){std::array<float,3> direction{},normal{};direction[axis]=1;normal[(axis+1)%3]=1;
            const char* title=axis==0?"X":axis==1?"Y":"Z";
            if(ImGui::Button(title))session_->edit("component.fields",{{"type","azure.hinge"},{"values",{{"axis",direction},{"normal",normal}}}});
            observeWidget(std::string("physics.axis.")+title);
            ui::disabledHint(locked, lockReason);
            if(axis<2)ImGui::SameLine();
        }
        ImGui::TextWrapped(ui::tr("Pick two rigid body references below, with at least one dynamic body. Anchors use each body's local origin. Angle limits bracket zero."));
    }
    ImGui::TextWrapped(ui::tr("Simulate runs physics with the editor camera. Pause, Step and Stop share the preview lifecycle. View > Helpers controls collision and hinge visualization."));
}
}
#endif
