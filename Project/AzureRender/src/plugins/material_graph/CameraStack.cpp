#include "ViewportTools.hpp"
#include "render/CameraProjection.hpp"
#include "runtime/ComponentRegistry.hpp"
#include "runtime/camera/GameCameraService.hpp"
#include "scene/SceneDescription.hpp"

namespace azurerender::material_graph {
namespace {
using Kind = CameraRenderType;
const char* name(Kind kind) {
    switch (kind) {
    case Kind::TargetTexture: return "TargetTexture";
    case Kind::Overlay: return "Overlay";
    default: return "Base";
    }
}

template<class T> std::optional<T> read(const EditorContext& c,const std::string& id,const char* type) {
    const auto data = c.componentData(id,type);
    if (data.is_null()) return {};
    const auto& meta = runtimeComponentRegistry().metadata();
    T result{};
    meta.decode(type,&result,{{"type",type},{"version",meta.type(type).version},{"data",data}});
    return result;
}
}

std::optional<Volume> volumeAt(const EditorContext& c,const std::string& id) {
    return read<Volume>(c,id,Volume::kTypeId);
}

Json CameraLayer::describe() const {
    return {{"camera",request.cameraId},{"type",name(request.renderType)},{"priority",request.priority},
        {"target",target},{"base",request.baseCamera},{"renderer",request.rendererId},
        {"inputs",request.dependsOn},{"mask",request.volumeMask},{"view",view}};
}

std::vector<CameraLayer> resolveLayers(const EditorContext& c) {
    CameraRegistry registry;
    const auto& scene = c.scene();
    const auto transforms = scene::resolveNodeWorldTransforms(scene.renderDescription());
    std::map<std::string,std::uint64_t> targets;
    std::map<std::string,std::string> names;
    ecs::World volumes;
    for (std::size_t i=0;i<scene.nodes.size();++i) {
        const auto& id = scene.nodes[i].id;
        if (const auto volume = volumeAt(c,id))
            volumes.addComponent(volumes.createEntity(),*volume);
        const auto camera = read<game::GameCamera>(c,id,"azure.camera");
        if (!camera || !camera->enabled) continue;
        CameraRenderRequest request;
        request.cameraId = id;
        request.priority = camera->priority;
        request.camera.view = gameCameraView(*camera,transforms[i]);
        if (const auto output = read<game::CameraOutput>(c,id,"azure.camera-output")) {
            request.renderType = cameraOutputType(output->renderType,output->target,output->baseCamera);
            request.volumeMask = output->volumeMask;
            request.rendererId = output->rendererId;
            request.baseCamera = output->baseCamera;
            if (!output->inputCamera.empty()) request.dependsOn.push_back(output->inputCamera);
            if (request.renderType==Kind::TargetTexture) {
                // Validate unique target ownership before allocating any GPU view.
                request.targetHandle = targets.emplace(output->target,targets.size()+1).first->second;
                names[id] = output->target;
            }
        }
        registry.submit(std::move(request));
    }
    const auto stack = registry.resolve();
    std::vector<CameraLayer> result;
    for (const auto& r:stack.ordered) {
        const auto settings = resolveCameraSettings(r,scene.renderSettings,volumes,runtimeComponentRegistry(),0.);
        const auto& grade = settings.grade;
        Json descriptor{{"position",r.camera.view.position},{"target",r.camera.view.target},
            {"extent",{480,270}},{"antiAliasing",0},
            {"grade",{{"exposureEv",grade.exposureEv},{"saturation",grade.saturation},
                      {"contrast",grade.contrast},{"tint",grade.tint},{"toneMappingEnabled",grade.toneMappingEnabled}}}};
        if (!r.rendererId.empty()) descriptor["renderer"]=r.rendererId;
        // Match the editor's document renderer. With mesh resources the
        // generic sample scene uses "character", including in offscreen views.
        else if (!scene.renderSettings.pipeline && !scene.resources.empty() &&
                 scene.renderSettings.sceneType==SceneType::Sample) descriptor["renderer"]="character";
        result.push_back({r,names[r.cameraId],std::move(descriptor)});
    }
    return result;
}

Lines cameraFrames(const ViewportOverlayRequest& request) {
    Lines lines;
    const auto& c = request.context;
    const auto world = scene::resolveNodeWorldTransforms(c.scene().renderDescription());
    for (std::size_t i=0;i<c.scene().nodes.size() && lines.size()<400;++i) {
        const auto& id = c.scene().nodes[i].id;
        if (!request.includesNode(id)) continue;
        const auto camera = read<game::GameCamera>(c,id,"azure.camera");
        if (!camera || !camera->enabled) continue;
        const auto view = gameCameraView(*camera,world[i]);
        constexpr std::array<float,4> color{.94F,.68F,.25F,1};
        std::array<Value,4> corners;
        for (int j=0;j<4;++j) {
            const auto ray = cameraPickRay(view,(j==1 || j==2)?1.F:0.F,j>1?1.F:0.F,16.F/9);
            corners[j] = internal::addVectors(ray.origin,internal::scaleVector(ray.direction,.75F));
            lines.push_back({ray.origin,corners[j],color,id});
        }
        for (int j=0;j<4;++j) lines.push_back({corners[j],corners[(j+1)%4],color,id});
    }
    return lines;
}
}
