#include "NarrativeWorkspace.hpp"
#include "plugins/narrative/NarrativeDocument.hpp"
#include "plugins/narrative/authoring/StoryAuthoring.hpp"
#include "plugins/narrative/stages/StoryLayout.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPluginUi.hpp"
#include <imgui.h>
#include <algorithm>
#include <limits>

namespace azurerender {
using Json=nlohmann::json;

namespace {
using Point=Layered2DProjection::Point;

// Resolve the visible layer under the pointer, in the same projection as
// the rendered scene. The placement offset lives before the layout fit.
story::PoseDrag hitPose(const StorySequencePreview& view,const Json& document,
                        const EditorViewportCanvas& canvas,Point mouse) {
    story::PoseDrag hit;
    if (!view.scene() || !view.frame() || !view.graph() || !view.layeredTools()) return hit;
    const auto& node=view.graph()->node(view.cursor().id);
    if (!node.contains("actors")) return hit;
    const auto& scene=*view.scene();
    const auto& frame=*view.frame();
    const Point extent{static_cast<float>(canvas.width),static_cast<float>(canvas.height)};
    const auto& image=canvas.image;
    const Point pixels{extent[0]/image[2],extent[1]/image[3]};
    const Point target{(mouse[0]-image[0])*pixels[0],(mouse[1]-image[1])*pixels[1]};
    float depth=std::numeric_limits<float>::lowest();
    for (const auto& place : node.at("actors")) {
        const auto actor=place.at("actor").get<std::string>();
        const auto& layers=document.at("cast").at(actor).at("layers");
        for (const auto& item : scene.items) {
            if (item.depth<depth || std::find(layers.begin(),layers.end(),item.id)==layers.end()) continue;
            const auto transform=Layered2DProjection::make(scene,frame,extent,item.id);
            if (!transform.visible) continue;
            const auto box=transform.project(item.rect);
            if (target[0]<box[0] || target[1]<box[1] ||
                target[0]>box[0]+box[2] || target[1]>box[1]+box[3]) continue;
            depth=item.depth;
            hit.actor=actor;
            hit.node=view.cursor().id;
            hit.pointer=hit.last=mouse;
            hit.offset=place.value("offset",Point{});
            hit.scale=place.value("scale",1.F);
        }
    }
    if (hit.busy()) {
        const story::StoryLayout layout(document);
        const float fit=Layered2DFrame::fit(layout.reference,layout.boxes[story::StoryLayout::Actors]);
        const float factor=Layered2DProjection::make(scene,frame,extent).scale*fit;
        hit.units={pixels[0]/factor,pixels[1]/factor};
    }
    return hit;
}

void movePose(const story::NodeEdit& edit,story::PoseDrag& drag,const Json& document,
              const EditorViewportCanvas& canvas) {
    const auto& view=narrative::sequence(edit.session);
    if (view.cursor().id!=edit.id || (drag.busy() && drag.node!=edit.id) ||
        ImGui::IsKeyPressed(ImGuiKey_Escape) || (drag.preview && !drag.preview->current())) {
        drag={};
        return;
    }
    const auto cursor=ImGui::GetMousePos();
    const Point point{cursor.x,cursor.y};
    if (canvas.hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
        drag=hitPose(view,document,canvas,point);
    if (!drag.busy()) return;
    if (point!=drag.last && (ImGui::IsMouseDown(ImGuiMouseButton_Left) || ImGui::IsMouseReleased(ImGuiMouseButton_Left))) {
        drag.last=point;
        const float dx=point[0]-drag.pointer[0],dy=point[1]-drag.pointer[1];
        const Point offset{drag.offset[0]+dx*drag.units[0],drag.offset[1]+dy*drag.units[1]};
        const auto scale=ImGui::GetIO().KeyShift
            ? std::clamp(drag.scale+dx/canvas.image[2]*2.F,.01F,100.F) : drag.scale;
        try {
            auto candidate=document;
            drag.value={{"offset",offset},{"scale",scale}};
            story::patchLine(candidate,{{"node",edit.id},{"field","pose"},{"actor",drag.actor},{"value",drag.value}});
            if (!drag.preview) drag.preview=std::make_shared<narrative::PreviewDraft>(edit.session);
            drag.preview->project(std::move(candidate),view.cursor().seconds);
        } catch (const std::exception& error) {
            edit.error=error.what();
            drag={};
            return;
        }
    }
    if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) return;
    if (drag.preview && drag.preview->current() && drag.last!=drag.pointer) {
        drag.preview.reset();
        edit.apply("story.node.pose.patch",{{"node",edit.id},{"actor",drag.actor},{"value",drag.value}});
    }
    drag={};
}
} // namespace

void NarrativeWorkspace::drawCanvas(const EditorViewportCanvas& canvas) {
    if (storyDocumentId_!=session_->context().documentId()) return;
    const bool active=storyActiveFrame_>=ImGui::GetFrameCount()-1 && !session_->building() &&
        !session_->playing() && storySnapshot_.contains("document") && !storyDraftNode_.empty() &&
        canvas.width && canvas.height && canvas.image[2]>0 && canvas.image[3]>0;
    if (!active || storyMode_!=StoryMode::Writing) pose_={};
    if ((!active || !canvas.sampling || storyMode_!=StoryMode::Explore) && hotspots_.busy()) hotspots_.cancel();
    if (!active) return;
    const auto& document=storySnapshot_.at("document");
    const auto edit=nodeEdit(canvas.ui);
    if (storyMode_==StoryMode::Writing) movePose(edit,pose_,document,canvas);
    if (!canvas.sampling) return;
    if (storyMode_==StoryMode::Layout) layout_.overlay(edit,document,canvas);
    if (storyMode_==StoryMode::Explore) hotspots_.overlay(edit,document,canvas);
}
} // namespace azurerender
