#include "ViewportTools.hpp"
#include "editor/EditorSession.hpp"
#include "editor/commands/EditorOperationGroups.hpp"
#include "render/CameraProjection.hpp"
#include <cmath>

namespace azurerender::material_graph {
namespace {
constexpr auto category="post-process-volume";
struct Axis {
    int index;
    float sign;
    bool blend;
    float& value(Volume& v) const {
        if (blend) return v.blendDistance;
        return v.shape==Volume::Shape::Box ? v.halfExtents[index] : v.radius;
    }
    Value point(const Volume& v) const {
        auto p=v.center;
        const float size=v.shape==Volume::Shape::Box ? v.halfExtents[index] : v.radius;
        p[index]+=sign*(size+(blend?v.blendDistance:0));
        return p;
    }
    std::string id() const {
        return std::string("mg.volume.")+(blend?"falloff.":"")+"xyz"[index]+(sign<0?"n":"p");
    }
    std::optional<float> parameter(const CameraPickRay& ray,const Value& center) const {
        const auto offset=internal::subtract(ray.origin,center);
        const float cos=ray.direction[index],denom=1-cos*cos;
        if (denom<.025F) return {};
        return sign*(offset[index]-cos*internal::dot(offset,ray.direction))/denom;
    }
};

struct Drag {
    Axis axis;
    Volume volume;
    std::string node,document;
    std::uint64_t revision;
    float from,initial;
    bool moved=false;
};

class Handles {
public:
    std::optional<Drag> drag;
    Lines collect(const ViewportOverlayRequest& request) const {
        Lines out;
        for (const auto& n:request.context.scene().nodes) {
            if (!request.includesNode(n.id)) continue;
            auto volume=volumeAt(request.context,n.id);
            if (!volume) continue;
            const auto lines=bounds(drag && drag->node==n.id ? drag->volume : *volume,n.id);
            if (out.size()+lines.size()>1450) break;
            out.insert(out.end(),lines.begin(),lines.end());
        }
        return out;
    }

    void draw(EditorSession& s,const EditorViewportCanvas& canvas) {
        const auto& c=s.context();
        const auto& policy=s.viewportOverlayPolicies();
        const auto* node=c.selectedNode();
        const auto& r=canvas.image;
        if (canvas.sampling || s.playing() || s.building() || !node || r[2]<16 || r[3]<16 ||
            (policy.count(category) && policy.at(category)=="hidden")) { drag.reset(); return; }
        const auto original=volumeAt(c,node->id);
        if (!original || original->shape==Volume::Shape::Global) { drag.reset(); return; }
        const auto& view=s.viewportView();
        const float d=canvas.ui.dpi, aspect=r[2]/r[3];
        const auto point = [&](const auto& uv){return ImVec2{r[0]+r[2]*uv[0],r[1]+r[3]*uv[1]};};
        const auto mouse = ImGui::GetMousePos();
        const auto ray = [&]{return cameraPickRay(view,(mouse.x-r[0])/r[2],(mouse.y-r[1])/r[3],aspect);};
        if (drag) {
            if (drag->document!=c.documentId() || drag->node!=node->id || drag->revision!=c.revision() ||
                ImGui::IsKeyPressed(ImGuiKey_Escape) || ImGui::GetIO().AppFocusLost) {
                drag.reset();
            } else {
                if (auto p=drag->axis.parameter(ray(),original->center); p && ImGui::IsMouseDragging(0,1)) {
                    drag->axis.value(drag->volume) = std::clamp(drag->initial+*p-drag->from,
                        drag->axis.blend?0.F:.001F,100000.F);
                    drag->moved=true;
                }
                if (!ImGui::IsMouseDown(0)) {
                    const auto edit=*drag;
                    drag.reset();
                    if (edit.moved && ImGui::IsMouseReleased(0)) {
                        Json args{{"node",edit.node},{"revision",edit.revision}};
                        if (edit.axis.blend) args["blendDistance"]=edit.volume.blendDistance;
                        else if (edit.volume.shape==Volume::Shape::Box) args["halfExtents"]=edit.volume.halfExtents;
                        else args["radius"]=edit.volume.radius;
                        s.edit("mg.volume",args);
                        return;
                    }
                }
            }
        }
        auto v=drag ? drag->volume : *original;
        // The registry owns explicitly selected policies. On first use only the
        // current selection is drawn, without changing the user's workspace.
        if (!policy.count(category)) {
            auto* draw=ImGui::GetWindowDrawList();
            draw->PushClipRect({r[0],r[1]},{r[0]+r[2],r[1]+r[3]},true);
            for (const auto& line:bounds(v,node->id)) {
                const auto p=projectCameraSegment(view,aspect,line.from,line.to);
                const auto& color=line.color;
                if (p) draw->AddLine(point(p->from),point(p->to),
                    ImGui::ColorConvertFloat4ToU32({color[0],color[1],color[2],color[3]}),1.6F*d);
            }
            draw->PopClipRect();
        }
        if (c.selectedNodes().size()!=1 || s.gizmo().active()) return;
        for (bool blend:{false,true}) for (int axis=0;axis<3;++axis) for (float sign:{-1.F,1.F}) {
            const Axis a{axis,sign,blend};
            if (blend && sign<0) continue;
            const auto target=a.point(v);
            const auto projected=projectCameraSegment(view,aspect,target,target);
            if (!projected) continue;
            const auto uv=projected->from;
            if (!a.parameter(cameraPickRay(view,uv[0],uv[1],aspect),v.center)) continue;
            auto pos=point(uv);
            const float h=8*d;
            // Keep a zero or very small blend distance directly draggable.
            // Attach the grip to the edge with a short screen-space leader.
            if (blend) {
                const auto edge=Axis{axis,sign,false}.point(v);
                const auto segment=projectCameraSegment(view,aspect,v.center,edge);
                if (!segment) continue;
                const auto start=point(segment->from),end=point(segment->to);
                const float dx=end.x-start.x,dy=end.y-start.y,len=std::hypot(dx,dy);
                if (len<1) continue;
                if (std::hypot(pos.x-end.x,pos.y-end.y)<h*2.5F) {
                    const ImVec2 grip{end.x+dx/len*h*2.5F,end.y+dy/len*h*2.5F};
                    auto* draw=ImGui::GetWindowDrawList();
                    draw->PushClipRect({r[0],r[1]},{r[0]+r[2],r[1]+r[3]},true);
                    draw->AddLine(pos,grip,IM_COL32(255,174,64,180),1.2F*d);
                    draw->PopClipRect();
                    pos=grip;
                }
            }
            if (pos.x<r[0]+h || pos.x>r[0]+r[2]-h || pos.y<r[1]+h || pos.y>r[1]+r[3]-h) continue;
            // A small transparent hit window prevents the host's scene picker
            // from consuming the same left click. The rest of the image stays live.
            const auto id=a.id();
            ImGui::SetNextWindowPos({pos.x-h,pos.y-h});
            ImGui::SetNextWindowSize({h*2,h*2});
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,{0,0});
            ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize,{0,0});
            const auto flags=ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoBackground|
                ImGuiWindowFlags_NoNav|ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoSavedSettings|
                ImGuiWindowFlags_NoFocusOnAppearing|ImGuiWindowFlags_NoDocking;
            if (ImGui::Begin(("##"+id).c_str(),nullptr,flags)) {
                ImGui::InvisibleButton("##grip",{2*h,2*h});
                const bool hot=ImGui::IsItemHovered() || (drag && drag->axis.id()==id);
                auto* draw=ImGui::GetWindowDrawList();
                const auto color=blend?IM_COL32(255,174,64,255):IM_COL32(91,192,255,255);
                draw->AddCircleFilled(pos,(hot?7:5)*d,IM_COL32(25,32,44,255));
                draw->AddCircleFilled(pos,(hot?5.5F:3.5F)*d,color);
                canvas.ui.observeRect(id,{pos.x-h,pos.y-h,h*2,h*2});
                if (hot) ImGui::SetTooltip("%s   %.3f m",blend?"混合距离":v.shape==Volume::Shape::Box?"半尺寸":"半径",a.value(v));
                if (!drag && ImGui::IsItemActivated())
                    if (const auto p=a.parameter(ray(),v.center))
                        drag=Drag{a,v,node->id,c.documentId(),c.revision(),*p,a.value(v)};
            }
            ImGui::End();
            ImGui::PopStyleVar(2);
        }
    }
};
}

void registerVolume(ViewportOverlayRegistry& overlays,EditRegistry& edits,EditorSession& session) {
    const auto handles=std::make_shared<Handles>();
    overlays.add(category,"PostProcess Volume",[handles](const auto& r){return handles->collect(r);});
    overlays.addCanvas(category,[handles,&session](const auto& canvas){handles->draw(session,canvas);});
    const editor_commands::ParameterTypes t;
    const auto schema=editor_commands::schema({{"node",t.text},{"revision",t.integer},
        {"halfExtents",t.vector},{"radius",t.number},{"blendDistance",t.number}},{"node"});
    edits.add({"mg.volume",1,schema,true,true,true},[&session](EditorContext& c,Json args) {
        // A transaction copies the contents and selection, while the revision
        // belongs to the live document that started the gesture.
        if (!c.selectedNode() || c.selectedNodes().size()!=1 || c.selectedNode()->id!=args.at("node") ||
            (args.contains("revision") && session.context().revision()!=args.at("revision")))
            throw EditRejection("选中体积或版本已变化。");
        const auto v=volumeAt(c,c.selectedNode()->id);
        args.erase("revision"); args.erase("node");
        if (!v || args.empty() || v->shape==Volume::Shape::Global ||
            (args.contains("radius") && v->shape!=Volume::Shape::Sphere) ||
            (args.contains("halfExtents") && v->shape!=Volume::Shape::Box))
            throw EditRejection("尺寸参数与当前体积形状不符。");
        c.setComponentFields(Volume::kTypeId,args);
        return c.componentData(c.selectedNode()->id,Volume::kTypeId);
    });
}
}
