#include "AzureRenderApp.hpp"
#include "app/EditorHostState.hpp"
#include "devtools/ShaderHotReloader.hpp"
#include "editor/EditorSession.hpp"
#include "editor/ImGuiEditorLayer.hpp"
#include "editor/preview/ThumbnailProviderRegistry.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "scenes/BuiltinRendererCatalog.hpp"
#include "extensions/RenderPipeline.hpp"
#include "assets/GeneratorRegistry.hpp"
#include "AzureRenderInternal.hpp"
#include <algorithm>
#include <fstream>
#include <cmath>
#include <set>
#include "assets/image/ImageEncoder.hpp"
using namespace azurerender;
using namespace azurerender::internal;
namespace {
std::unique_ptr<ISceneRenderer> createPreviewPipeline(const std::string& renderer, const std::vector<std::string>& features) {
    return BuiltinRendererCatalog::createPipeline({renderer, features});
}
const char* reloadStateName(ShaderReloadState state){
    switch(state){case ShaderReloadState::Idle:return "Idle";case ShaderReloadState::Compiling:return "Compiling";
    case ShaderReloadState::Ready:return "Ready";case ShaderReloadState::Error:return "Error";case ShaderReloadState::Cancelled:return "Cancelled";}
    throw std::logic_error("Unknown shader reload state");
}
}
RenderViewDescriptor AzureRenderApp::previewDescriptor(const nlohmann::json& parameters){
    RenderContext base;buildRenderContext(base);RenderViewDescriptor descriptor;
    descriptor.rendererId=parameters.value("renderer",std::string(sceneTypeName(renderSettings_.sceneType)));
    if(base.scene.resources.empty() && !parameters.contains("renderer"))descriptor.rendererId="sample";
    if (!parameters.contains("renderer") && renderSettings_.pipeline) {
        descriptor.rendererId = renderSettings_.pipeline->pipelineId;
        descriptor.featureIds = renderSettings_.pipeline->featureIds;
    }
    if (parameters.contains("features"))
        descriptor.featureIds = parameters.at("features").get<std::vector<std::string>>();
    descriptor.scene=base.scene;descriptor.settings=effectiveRenderSettings_;
    descriptor.msaaSamples=engineSettings_->get("render.msaaSamples").get<unsigned>();
    descriptor.multisampleStencil=engineSettings_->get("render.multisampleStencil").get<bool>();
    descriptor.reuseMsaaAttachments = engineSettings_->get("render.reuseMsaaAttachments").get<bool>();
    if(auto session=runOptions_.editorSession;session && session->viewportDiagnosticMode()){
        const auto source=engineSettings_->source("render.diagnosticView");
        descriptor.settings.diagnosticView=source==SettingSource::Default
            ?renderSettings_.diagnosticView:engineSettings_->get("render.diagnosticView").get<unsigned>();
    }
    descriptor.sceneWorldCoordinates=base.sceneWorldCoordinates;
    if(parameters.contains("antiAliasing")){
        descriptor.settings.antiAliasing=parameters.at("antiAliasing").get<int>();validateRenderSettings(descriptor.settings);
    }
    if(parameters.contains("grade")){
        const auto& grade=parameters.at("grade");auto& result=descriptor.settings.grade;
        if(!grade.is_object())throw EditRejection("Preview grade requires an object");
        const std::set<std::string> fields{"exposureEv","saturation","contrast","tint","toneMappingEnabled"};
        for(const auto& field:grade.items())if(!fields.count(field.key()))throw EditRejection("Unknown preview grade field");
        result.exposureEv=grade.value("exposureEv",result.exposureEv);result.saturation=grade.value("saturation",result.saturation);
        result.contrast=grade.value("contrast",result.contrast);result.tint=grade.value("tint",result.tint);
        result.toneMappingEnabled=grade.value("toneMappingEnabled",result.toneMappingEnabled);validateRenderSettings(descriptor.settings);
    }
    if(parameters.contains("extent")){const auto size=parameters.at("extent").get<std::array<std::uint32_t,2>>();descriptor.extent={size[0],size[1]};}
    if(parameters.contains("position"))descriptor.cameraPosition=parameters.at("position").get<std::array<float,3>>();
    else descriptor.cameraPosition=cameraPosition_;
    if(parameters.contains("target"))descriptor.cameraTarget=parameters.at("target").get<std::array<float,3>>();
    else descriptor.cameraTarget=cameraTarget_;
    // UNORM presentation expects encoded samples; sRGB presentation encodes linear samples.
    descriptor.transfer=(gpu_.output().format==VK_FORMAT_B8G8R8A8_SRGB || gpu_.output().format==VK_FORMAT_R8G8B8A8_SRGB)
        ?ViewColorTransfer::Linear:ViewColorTransfer::SrgbEncoded;
    const auto transfer=parameters.value("transfer",std::string());
    if(transfer=="srgb")descriptor.transfer=ViewColorTransfer::SrgbEncoded;
    else if(transfer=="linear")descriptor.transfer=ViewColorTransfer::Linear;
    else if(!transfer.empty())throw EditRejection("Preview transfer requires linear or srgb");
    return descriptor;
}
void AzureRenderApp::initializeDevtools(){
    RenderContext base;buildRenderContext(base);
    editorState_->renderViews=std::make_unique<RenderViewService>(base,[](const std::string& id){return BuiltinRendererCatalog::createRegistry().create(id);},
        [this]{vkCheck(vkDeviceWaitIdle(gpu_.info().device),"vkDeviceWaitIdle(previews)");},engineSettings_->get("developer.maxViews").get<std::size_t>(), createPreviewPipeline);
    if (!runOptions_.shaderReloadConfig.empty()) {
        const auto config = std::filesystem::u8path(runOptions_.shaderReloadConfig);
        editorState_->shaderReloader = std::make_unique<ShaderHotReloader>(loadShaderReloadOptions(config));
    }
    if(!runOptions_.previewViews.empty()){
        const auto path=std::filesystem::u8path(runOptions_.previewViews);
        if(std::filesystem::file_size(path)>2097152)throw std::invalid_argument("Preview descriptors exceed source budget");
        std::ifstream input(path);input>>editorState_->toolViewDescriptors;
        if(editorState_->toolViewDescriptors.at("schemaVersion")!=1 || !editorState_->toolViewDescriptors.at("views").is_array() || editorState_->toolViewDescriptors.at("views").size()>3)
            throw std::invalid_argument("Preview descriptors require version 1 and at most three views");
        for(const auto& descriptor:editorState_->toolViewDescriptors.at("views")){const auto handle=editorState_->renderViews->create(previewDescriptor(descriptor));editorState_->toolViews.push_back(handle);editorState_->renderViews->request(handle);}
    }
    if(auto session=runOptions_.editorSession){
        editorState_->previewDocumentRevision=session->context().revision();
        editorState_->thumbnails=std::make_unique<AssetThumbnailService>(*editorState_->renderViews);
        session->setDeveloperServices({[this](std::uint64_t value){
            PreviewImage image;const auto description=editorState_->renderViews->describe(value);
            if(!description.at("renderCount").get<std::uint64_t>())return image;
            image.handle=value;image.image=editorState_->renderViews->sample(value,frameExecution_.nextSubmission());image.sampler=screenAttachmentSampler_;
            image.width=description.at("extent").at(0).get<std::uint32_t>();image.height=description.at("extent").at(1).get<std::uint32_t>();return image;
        },[this]{return previewOperation("developer.describe",nlohmann::json::object());},
            [this](const std::string& name,const nlohmann::json& parameters){return previewOperation(name,parameters);},
            [this](const std::string& id) -> std::uint64_t {
                return requestAssetThumbnail(id, true).first;
            }});
    }
}
std::pair<std::uint64_t, std::filesystem::path> AzureRenderApp::requestAssetThumbnail(std::string id, bool deferred) {
    if(!editorState_->thumbnails || !runOptions_.editorSession->context().isProject())throw EditRejection("Asset thumbnails require a project database");
    auto& assets=runOptions_.editorSession->context().assets();
    if(!assets.records().count(id)){
        const auto resources=runOptions_.editorSession->context().resourceStatuses();
        const auto reference=std::find_if(resources.begin(),resources.end(),[&](const auto& value){return value.id==id;});
        if(reference==resources.end())throw EditRejection("Unknown model asset reference");
        const auto record=std::find_if(assets.records().begin(),assets.records().end(),[&](const auto& entry){
            std::error_code error;return std::filesystem::equivalent(entry.second.path,reference->path,error) && !error;});
        if(record==assets.records().end())throw EditRejection("Model reference has no registered asset");
        id=record->first;
    }
    const auto& record=assets.records().at(id);
    const ThumbnailSourceRevision source{assets.project().file, assets.version()};
    if (deferred) {
        if (auto handle = editorState_->thumbnails->findCurrent(id, source)) return {handle, record.path};
    }
    const auto provided=ThumbnailProviderRegistry::builtins().describe(record,assets,runOptions_.editorSession->context().project().file.parent_path()/".azure/previews",previewDescriptor(nlohmann::json::object()));
    const auto handle=editorState_->thumbnails->request(provided.key,provided.view,source, deferred);
    return {handle, record.path};
}
nlohmann::json AzureRenderApp::previewOperation(const std::string& operation,const nlohmann::json& parameters){
    if(operation=="developer.describe"){
        auto views=nlohmann::json::array();for(const auto handle:editorState_->toolViews)views.push_back(editorState_->renderViews->describe(handle));
        const auto status=editorState_->shaderReloader?editorState_->shaderReloader->status():ShaderReloadStatus{};
        return {{"schemaVersion",1},{"shaderAvailable",static_cast<bool>(editorState_->shaderReloader)},{"shaderState",reloadStateName(status.state)},
            {"shaderGeneration",status.activeGeneration},{"shaderReplacements",editorState_->shaderReplacements},{"shaderDiagnostic",status.diagnostic},
            {"views",views},{"camera",editorState_->cameraPreview?editorState_->renderViews->describe(editorState_->cameraPreview):nlohmann::json(nullptr)},
            {"thumbnails",editorState_->thumbnails?editorState_->thumbnails->describe():nlohmann::json::array()},
            {"completedSubmission",frameExecution_.completed()},{"diagnostic",editorState_->previewDiagnostic}};
    }
    if(operation=="developer.shader-rebuild"){
        if(!editorState_->shaderReloader)throw EditRejection("Shader source service is unavailable");editorState_->shaderReloader->requestRebuild();return previewOperation("developer.describe",{});
    }
    if(operation=="developer.shader-cancel"){
        if(!editorState_->shaderReloader)throw EditRejection("Shader source service is unavailable");editorState_->shaderReloader->cancel();return true;
    }
    if(operation=="preview.create"){
        const auto handle=editorState_->renderViews->create(previewDescriptor(parameters));editorState_->toolViews.push_back(handle);editorState_->renderViews->request(handle);return {{"handle",handle}};
    }
    if(operation=="preview.request"){editorState_->renderViews->request(parameters.at("handle").get<std::uint64_t>());return true;}
    if(operation=="preview.inspect")return editorState_->renderViews->describe(parameters.at("handle").get<std::uint64_t>());
    if(operation=="preview.capture"){
        const auto handle=parameters.at("handle").get<std::uint64_t>();
        const auto label=parameters.at("label").get<std::string>();
        if(label.empty() || label.size()>128 || label.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_")!=std::string::npos)
            throw EditRejection("Preview label requires a portable basename");
        const auto description=editorState_->renderViews->describe(handle);
        vkCheck(vkDeviceWaitIdle(gpu_.info().device),"vkDeviceWaitIdle(view capture)");
        frameExecution_.retireAll();editorState_->renderViews->complete(frameExecution_.completed());
        auto pixels=editorState_->renderViews->readPixels(handle);
        if(description.at("outputFormat")=="rgba8-linear")for(std::size_t i=0;i<pixels.size();++i)if(i%4!=3){
            const auto linear=pixels[i]/255.F;
            const auto encoded=linear<=.0031308F?linear*12.92F:1.055F*std::pow(linear,1.F/2.4F)-.055F;
            pixels[i]=static_cast<unsigned char>(std::clamp(std::round(encoded*255.F),0.F,255.F));
        }
        const auto output=resourceLocator_.captureDirectory()/(label+".png");std::filesystem::create_directories(output.parent_path());
        const auto width=description.at("extent").at(0).get<int>(),height=description.at("extent").at(1).get<int>();
        writeRgba8Png(output,static_cast<unsigned>(width),static_cast<unsigned>(height),pixels.data());
        return {{"path",output.u8string()},{"view",description}};
    }
    if(operation=="preview.resize"){
        const auto extent=parameters.at("extent").get<std::array<std::uint32_t,2>>();editorState_->renderViews->resize(parameters.at("handle").get<std::uint64_t>(),{extent[0],extent[1]});return true;
    }
    if(operation=="preview.release"){
        const auto handle=parameters.at("handle").get<std::uint64_t>();
        if(std::find(editorState_->toolViews.begin(),editorState_->toolViews.end(),handle)==editorState_->toolViews.end())
            throw EditRejection("Release requires a view owned by preview.create; cached views use their owning service");
        editorState_->renderViews->release(handle);
        editorState_->toolViews.erase(std::remove(editorState_->toolViews.begin(),editorState_->toolViews.end(),handle),editorState_->toolViews.end());return true;
    }
    if(operation=="preview.camera"){
        if(!parameters.at("enabled").get<bool>()){if(editorState_->cameraPreview)editorState_->renderViews->release(editorState_->cameraPreview);editorState_->cameraPreview=0;return nullptr;}
        if(!editorState_->cameraPreview){auto descriptor=previewDescriptor(parameters);descriptor.extent={320,180};editorState_->cameraPreview=editorState_->renderViews->create(descriptor);}
        editorState_->renderViews->setCamera(editorState_->cameraPreview,parameters.value("position",cameraPosition_),parameters.value("target",cameraTarget_));
        editorState_->renderViews->request(editorState_->cameraPreview);return {{"handle",editorState_->cameraPreview}};
    }
    if(operation=="preview.asset"){
        const auto [handle, path] = requestAssetThumbnail(parameters.at("asset").get<std::string>(), false);
        return {{"handle",handle},{"path",path.u8string()},{"view",editorState_->renderViews->describe(handle)}};
    }
    if(operation=="preview.clear"){invalidatePreviews();return true;}
    throw EditRejection("Unknown development operation");
}
void AzureRenderApp::invalidatePreviews(bool keepCurrentThumbnails){
    const auto session=runOptions_.editorSession;
    if(keepCurrentThumbnails && editorState_->thumbnails && session && session->context().isProject()){
        const auto& context=session->context();
        const auto& assets=context.assets();
        const auto cache=context.project().file.parent_path()/".azure/previews";
        const auto settings=previewDescriptor(nlohmann::json::object());
        editorState_->thumbnails->invalidateStale([&](const ThumbnailKey& key){
            const auto record=assets.records().find(key.assetId);
            if(record==assets.records().end())return false;
            try{
                return ThumbnailProviderRegistry::builtins().describe(record->second,assets,cache,settings).key==key;
            }catch(const std::exception&){
                return false;
            }
        });
        for(const auto handle:editorState_->toolViews)editorState_->renderViews->release(handle);
        if(editorState_->cameraPreview)editorState_->renderViews->release(editorState_->cameraPreview);
    }else{
        if(editorState_->thumbnails)editorState_->thumbnails->clear();
        if(editorState_->renderViews)editorState_->renderViews->clear();
    }
    editorState_->toolViews.clear();
    editorState_->cameraPreview=0;
    // A reload can replace views later in the same frame.
    if(session)editorState_->previewDocumentRevision=session->context().revision();
}
void AzureRenderApp::pollDevtools(){
    if(editorState_->renderViews)editorState_->renderViews->complete(frameExecution_.completed());
    if(auto session=runOptions_.editorSession;session && editorState_->previewDocumentRevision!=session->context().revision()){
        invalidatePreviews();
    }
    if (editorState_->thumbnails) editorState_->thumbnails->preparePending();
    if(!editorState_->shaderReloader || editorState_->editorSceneReload)return;
    editorState_->shaderReloader->poll();const auto candidate=editorState_->shaderReloader->candidate();if(!candidate)return;
    RenderContext context;buildRenderContext(context);context.shaderDirectory=candidate->directory.u8string();
    std::unique_ptr<ISceneRenderer> replacement;
    std::unique_ptr<RenderViewService> nextViews;
    std::unique_ptr<AssetThumbnailService> nextThumbnails;
    auto nextDirectory=candidate->directory.u8string();
    try{
        const auto id=sceneRenderer_?std::string(sceneRenderer_->name()):std::string("sample");
        replacement=BuiltinRendererCatalog::createDocumentPipeline(renderSettings_,id);validateSceneRendererCapabilities(replacement->capabilities());
        replacement->onLoad(context);
        nextViews=std::make_unique<RenderViewService>(context,[](const auto& renderer){return BuiltinRendererCatalog::createRegistry().create(renderer);},
            [this]{vkCheck(vkDeviceWaitIdle(gpu_.info().device),"vkDeviceWaitIdle(previews)");},engineSettings_->get("developer.maxViews").get<std::size_t>(), createPreviewPipeline);
        if(runOptions_.editorSession)nextThumbnails=std::make_unique<AssetThumbnailService>(*nextViews);
        vkCheck(vkDeviceWaitIdle(gpu_.info().device),"vkDeviceWaitIdle(shader candidate)");frameExecution_.retireAll();
        invalidatePreviews();if(editorState_->renderViews)editorState_->renderViews->complete(frameExecution_.completed());
        if(editorState_->editorLayer)editorState_->editorLayer->completePreviewTextures(frameExecution_.completed());
        if(preparedRenderer_){RenderContext previous;buildRenderContext(previous);preparedRenderer_->onUnload(previous);preparedRenderer_.reset();preparedRendererReady_=false;}
        screenBlackout_.reset();
        RenderContext previous;buildRenderContext(previous);sceneRenderer_->onUnload(previous);sceneRenderer_=std::move(replacement);
        editorState_->activeShaderDirectory.swap(nextDirectory);
        editorState_->thumbnails.reset();editorState_->renderViews.swap(nextViews);editorState_->thumbnails.swap(nextThumbnails);
        editorState_->shaderReloader->finishCandidate(true,{});++editorState_->shaderReplacements;
    }catch(const std::exception& error){
        if(replacement){try{replacement->onUnload(context);}catch(...){}}
        editorState_->shaderReloader->finishCandidate(false,error.what());RuntimeDiagnostics::instance().info("shader-reload",error.what());
    }
}
void AzureRenderApp::finishDevtools(){
    if(!editorState_->renderViews)return;
    vkCheck(vkDeviceWaitIdle(gpu_.info().device),"vkDeviceWaitIdle(preview capture)");frameExecution_.retireAll();editorState_->renderViews->complete(frameExecution_.completed());
    editorState_->devtoolsReport=previewOperation("developer.describe",{});
    if(!runOptions_.previewViews.empty()){
        const auto output=std::filesystem::u8path(runOptions_.runtimeReportPath).parent_path()/"preview-images";
        std::filesystem::create_directories(output);
        for(std::size_t i=0;i<editorState_->toolViews.size();++i){
            const auto description=editorState_->renderViews->describe(editorState_->toolViews[i]);const auto pixels=editorState_->renderViews->readPixels(editorState_->toolViews[i]);
            const auto width=description.at("extent").at(0).get<int>(),height=description.at("extent").at(1).get<int>();
            const auto image=output/(std::to_string(i)+".png");
            writeRgba8Png(image,static_cast<unsigned>(width),static_cast<unsigned>(height),pixels.data());
        }
        editorState_->devtoolsReport["captures"]=editorState_->toolViews.size();
    }
}
