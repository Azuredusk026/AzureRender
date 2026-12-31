#pragma once
#include "extensions/ISceneRenderer.hpp"
#include "render/RenderSettings.hpp"
#include "render/RendererProfile.hpp"
#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <nlohmann/json.hpp>
#include <thread>
namespace azurerender {
struct RenderReloadSettings;
class RenderReloadService;
using RenderViewHandle=std::uint64_t;
enum class ViewColorTransfer { Linear, SrgbEncoded };
struct RenderViewDescriptor {
    std::string rendererId;
    VkExtent2D extent{128,128};
    std::array<float,3> cameraPosition{2,1,3},cameraTarget{0,0,0};
    scene::SceneDescription scene;
    RenderSettings settings;
    bool sceneWorldCoordinates=false;
    ViewColorTransfer transfer=ViewColorTransfer::Linear;
    bool useFrameScene=false;
    std::optional<std::vector<std::string>> featureIds;
    // Only MSAA views allocate these attachments. Defaults preserve existing view callers.
    std::uint32_t msaaSamples=4;
    bool multisampleStencil=false;
    bool reuseMsaaAttachments = false;
    std::optional<RendererProfile> profile;
    // For private, incrementally prepared views. Zero requests synchronous
    // material uploads. Shared preparations keep the host's cache policy.
    std::size_t textureUploadBytesPerFrame = 8u * 1024 * 1024;
};
struct RenderViewSample {
    VkImageView view;
    RenderGraph::ResourceId resource;
    VkImageLayout layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
};
class RenderViewService final {
public:
    using Factory=std::function<std::unique_ptr<ISceneRenderer>(const std::string&)>;
    using PipelineFactory = std::function<std::unique_ptr<ISceneRenderer>(const std::string&, const std::vector<std::string>&)>;
    RenderViewService(RenderContext, Factory, std::function<void()> waitIdle, std::size_t capacity=3,
                      PipelineFactory pipelineFactory={});
    ~RenderViewService();
    void setScheduledCommandBuffer(VkCommandBuffer command);
    RenderViewHandle create(const RenderViewDescriptor&);
    RenderViewHandle createDeferred(const RenderViewDescriptor&);
    // Polling is automatic before offscreen graph declarations. Passing an
    // empty configuration stops watching and preserves the accepted view.
    void watch(RenderViewHandle, RenderReloadSettings);
    const RenderReloadService* reload(RenderViewHandle) const;
    // The caller's prepared meshes are borrowed for this preparation step.
    bool prepare(RenderViewHandle, decltype(RenderContext::preparedMeshes), double budgetMs,
                 bool backgroundPipelines = false, SceneViewPreparation* preparation = nullptr);
    void request(RenderViewHandle);
    void resize(RenderViewHandle,VkExtent2D);
    void setCamera(RenderViewHandle,const std::array<float,3>&,const std::array<float,3>&);
    void setCamera(RenderViewHandle,const CameraViewDescriptor&);
    void schedule(RenderGraph&,const SceneFrameData&,const RenderContext&,std::uint64_t submission);
    bool submitted(std::uint64_t submission) noexcept;
    // Only cancel work that has not been accepted by the queue.
    bool cancel(std::uint64_t submission) noexcept;
    void complete(std::uint64_t submission);
    // Every UI/capture read advances lifetime, including cached static output.
    // Pending resize returns no image until previous GPU uses complete.
    VkImageView sample(RenderViewHandle,std::uint64_t submission);
    std::optional<RenderViewSample> sampleForGraph(RenderViewHandle,RenderGraph&,std::uint64_t submission);
    void release(RenderViewHandle);
    std::uint64_t lastUseSubmission(RenderViewHandle) const;
    nlohmann::json describe(RenderViewHandle) const;
    std::vector<unsigned char> readPixels(RenderViewHandle);
    void clear();
private:
    RenderViewHandle createView(const RenderViewDescriptor&, bool deferLoad);
    struct State;
    std::unique_ptr<State> state_;
};
}
