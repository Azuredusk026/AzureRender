#include "EmitterPreview.hpp"
#include "editor/EditorSession.hpp"
#include "render/CameraProjection.hpp"
#include "scene/ParticleSampling.hpp"
#include "scene/SceneDescription.hpp"
#include <imgui.h>

namespace azurerender::vfx_editor {
namespace {
using namespace internal;
using Lines = std::vector<ViewportOverlayLine>;
using Color = std::array<float,4>;
constexpr Color boundary{.28F,.72F,1,.95F}, motion{1,.67F,.2F,1};
constexpr auto category = "vfx-emitter";

void geometry(Lines& lines, const Emitter& e, const Matrix4& model, const std::string& id) {
    using scene::particles::unit;
    const auto line = [&](Vector3 a, Vector3 b, Color color) {
        lines.push_back({transformPosition(model,addVectors(e.origin,a)),
                         transformPosition(model,addVectors(e.origin,b)),color,id});
    };
    const bool sphere = vectorLength(e.direction)<1e-6F;
    const auto forward = unit(e.direction,{0,0,1});
    const auto right = unit(cross(std::abs(forward[1])>.999F ? Vector3{0,0,1} : Vector3{0,1,0},forward),{1,0,0});
    const Vector3 axes[]{right,cross(forward,right),forward};
    if (vectorLength(e.extent)>0) {
        Vector3 points[8]{};
        for (int i=0; i<8; ++i)
            for (int k=0; k<3; ++k)
                points[i] = addVectors(points[i],scaleVector(axes[k],(i&(1<<k) ? .5F : -.5F)*e.extent[k]));
        for (int i=0; i<8; ++i)
            for (int k=0; k<3; ++k)
                if (!(i&(1<<k)) && e.extent[k]>0) line(points[i],points[i|(1<<k)],boundary);
    }
    const float length = std::clamp(e.speedMax*std::min(1.F,e.lifetime),.25F,1000.F);
    const auto arrow = [&](Vector3 axis, Vector3 side) {
        const auto end = scaleVector(axis,length);
        line({},end,motion);
        for (const float sign : {-1.F,1.F})
            line(end,addVectors(scaleVector(end,.8F),scaleVector(side,sign*.08F*length)),motion);
    };
    if (!sphere) arrow(forward,right);
    else {
        for (int k=0; k<3; ++k) {
            const auto& axis = axes[k];
            const auto& side = axes[(k+1)%3];
            auto prev = scaleVector(axis,length);
            for (int i=1; i<=24; ++i) {
                const float a = scene::particles::tau*i/24;
                const auto next = addVectors(scaleVector(axis,length*std::cos(a)),
                                             scaleVector(side,length*std::sin(a)));
                line(prev,next,boundary);
                prev = next;
            }
            arrow(axis,side);
            arrow(scaleVector(axis,-1),side);
        }
    }
}

Lines collect(const ViewportOverlayRequest& request) {
    const auto& scene = request.scene ? *request.scene : request.context.scene();
    const auto world = scene::resolveNodeWorldTransforms(scene.renderDescription());
    Lines result;
    for (std::size_t i=0; i<scene.nodes.size() && result.size()<1900; ++i) {
        const auto& node = scene.nodes[i];
        if (const auto* e = emitter(&node); e && request.includesNode(node.id))
            geometry(result,*e,world[i],node.id);
    }
    return result;
}
}

void registerOverlay(ViewportOverlayRegistry& overlays, EditorSession& session) {
    overlays.add(category,"VFX emitters",collect);
    // Default to the current selection without installing any persistent window
    // policy. An explicit View menu policy owns rendering from then on.
    overlays.addCanvas(category,[&session](const EditorViewportCanvas& canvas) {
        const auto& c = session.context();
        const auto& r = canvas.image;
        if (session.playing() || canvas.sampling || r[3]<=0 || session.viewportOverlayPolicies().count(category) ||
            !emitter(c.selectedNode())) return;
        const auto selected = session.selection().selected();
        const auto lines = collect({c,session.viewportView(),nullptr,nullptr,&selected});
        auto* draw = ImGui::GetWindowDrawList();
        draw->PushClipRect({r[0],r[1]},{r[0]+r[2],r[1]+r[3]},true);
        const auto point = [&](const auto& p) { return ImVec2(r[0]+p[0]*r[2],r[1]+p[1]*r[3]); };
        for (const auto& l : lines) {
            const auto segment = projectCameraSegment(session.viewportView(),r[2]/r[3],l.from,l.to);
            if (!segment) continue;
            const auto& v = l.color;
            draw->AddLine(point(segment->from),point(segment->to),
                ImGui::ColorConvertFloat4ToU32({v[0],v[1],v[2],v[3]}),1.5F*canvas.ui.dpi);
        }
        draw->PopClipRect();
    });
}
}
