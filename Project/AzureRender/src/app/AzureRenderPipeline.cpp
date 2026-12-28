#include "AzureRenderApp.hpp"
#include "foundation/SettingRegistry.hpp"
#include "AzureRenderInternal.hpp"
#include "rhi/RenderPassDescription.hpp"

#include <array>
#include <cstddef>
#include <string>
#include <vector>

using namespace azurerender::internal;

void AzureRenderApp::createRenderPass() {
    VkAttachmentDescription colorAttachment{};
    colorAttachment.format = kHdrSceneColorFormat;
    colorAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
    colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    colorAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    colorAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    colorAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    colorAttachment.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkAttachmentReference colorReference{};
    colorReference.attachment = 0;
    colorReference.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    VkAttachmentDescription depthAttachment{};
    depthAttachment.format = depthFormat_;
    depthAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
    depthAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depthAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    depthAttachment.stencilLoadOp = materialStencil_ ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    depthAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depthAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    depthAttachment.finalLayout =
        VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;

    VkAttachmentReference depthReference{};
    depthReference.attachment = 1;
    depthReference.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    VkAttachmentDescription normalAttachment{};
    normalAttachment.format = normalFormat_;
    normalAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
    normalAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    normalAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    normalAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    normalAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    normalAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    normalAttachment.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkAttachmentReference normalReference{};
    normalReference.attachment = 2;
    normalReference.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    const std::array colorReferences = {
        colorReference,
        normalReference,
        VkAttachmentReference{3,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},
    };

    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount =
        static_cast<std::uint32_t>(colorReferences.size());
    subpass.pColorAttachments = colorReferences.data();
    subpass.pDepthStencilAttachment = &depthReference;

    std::array<VkSubpassDependency, 2> dependencies{};
    dependencies[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    dependencies[0].dstSubpass = 0;
    dependencies[0].srcStageMask =
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT
        | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    dependencies[0].dstStageMask = dependencies[0].srcStageMask;
    dependencies[0].dstAccessMask =
        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT
        | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    dependencies[1].srcSubpass = 0;
    dependencies[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    dependencies[1].srcStageMask =
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT
        | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    dependencies[1].dstStageMask =
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT
        | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dependencies[1].srcAccessMask =
        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT
        | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    dependencies[1].dstAccessMask =
        VK_ACCESS_SHADER_READ_BIT
        | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT
        | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

    auto displayMaskAttachment=colorAttachment;displayMaskAttachment.format=VK_FORMAT_R8_UNORM;
    const std::array attachments = {
        colorAttachment,
        depthAttachment,
        normalAttachment,
        displayMaskAttachment,
    };
    VkRenderPassCreateInfo createInfo{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    createInfo.attachmentCount = static_cast<std::uint32_t>(attachments.size());
    createInfo.pAttachments = attachments.data();
    createInfo.subpassCount = 1;
    createInfo.pSubpasses = &subpass;
    createInfo.dependencyCount =
        static_cast<std::uint32_t>(dependencies.size());
    createInfo.pDependencies = dependencies.data();

    scenePassDescription_.reset();
    try{scenePassDescription_=std::make_shared<const azurerender::rhi::RenderPassDesc>(azurerender::rhi::describeRenderPass(createInfo));}
    catch(const std::invalid_argument&){/* Optional split metadata is unavailable. */}
    vkCheck(vkCreateRenderPass(gpu_.info().device, &createInfo, nullptr, &renderPass_), "vkCreateRenderPass");
}

void AzureRenderApp::createPostProcessRenderPass() {
    VkAttachmentDescription colorAttachment{};
    colorAttachment.format = gpu_.output().format;
    colorAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
    colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    colorAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    colorAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    colorAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    colorAttachment.finalLayout = editorUiEnabled_
        ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
        : gpu_.presentationOutputLayout();

    VkAttachmentReference colorReference{};
    colorReference.attachment = 0;
    colorReference.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &colorReference;

    std::array<VkSubpassDependency, 2> dependencies{};
    dependencies[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    dependencies[0].dstSubpass = 0;
    dependencies[0].srcStageMask =
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT
        | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    dependencies[0].dstStageMask =
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT
        | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dependencies[0].srcAccessMask =
        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT
        | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    dependencies[0].dstAccessMask =
        VK_ACCESS_SHADER_READ_BIT
        | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT
        | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    dependencies[0].dependencyFlags = VK_DEPENDENCY_BY_REGION_BIT;
    dependencies[1].srcSubpass = 0;
    dependencies[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    dependencies[1].srcStageMask =
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dependencies[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    dependencies[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    dependencies[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    dependencies[1].dependencyFlags = VK_DEPENDENCY_BY_REGION_BIT;

    VkRenderPassCreateInfo createInfo{
        VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    createInfo.attachmentCount = 1;
    createInfo.pAttachments = &colorAttachment;
    createInfo.subpassCount = 1;
    createInfo.pSubpasses = &subpass;
    createInfo.dependencyCount =
        static_cast<std::uint32_t>(dependencies.size());
    createInfo.pDependencies = dependencies.data();
    vkCheck(
        vkCreateRenderPass(
            gpu_.info().device,
            &createInfo,
            nullptr,
            &postProcessRenderPass_),
        "vkCreateRenderPass(post process)");
}

void AzureRenderApp::createEditorUiRenderPass() {
    if (!editorUiEnabled_) {
        return;
    }
    VkAttachmentDescription colorAttachment{};
    colorAttachment.format = gpu_.output().format;
    colorAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
    colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    colorAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    colorAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    colorAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    colorAttachment.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

    VkAttachmentReference colorReference{};
    colorReference.attachment = 0;
    colorReference.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &colorReference;

    VkSubpassDependency dependency{};
    dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
    dependency.dstSubpass = 0;
    dependency.srcStageMask =
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dependency.dstStageMask =
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT
        | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dependency.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    dependency.dstAccessMask =
        VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    dependency.dependencyFlags = VK_DEPENDENCY_BY_REGION_BIT;

    VkRenderPassCreateInfo createInfo{
        VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    createInfo.attachmentCount = 1;
    createInfo.pAttachments = &colorAttachment;
    createInfo.subpassCount = 1;
    createInfo.pSubpasses = &subpass;
    createInfo.dependencyCount = 1;
    createInfo.pDependencies = &dependency;
    vkCheck(
        vkCreateRenderPass(
            gpu_.info().device, &createInfo, nullptr, &editorUiRenderPass_),
        "vkCreateRenderPass(editor UI)");
}

void AzureRenderApp::createGraphicsPipeline() {
    createSpatialAntiAliasingResources();
    const auto grade = qa_.showcase ? postProcessRenderPass_ : spatialAntiAliasing_.at(0)->inputPass();
    const azurerender::DisplayPipelines::Targets targets{
        postProcessDescriptorSetLayout_, grade, postProcessRenderPass_, qa_.showcase,
        engineSettings_ && engineSettings_->get("render.bloomPyramidLevels").get<int>() > 0};
    displayPipelines_.emplace(*rhi_, resourceLocator_.shaderDirectory(), targets);
}

void AzureRenderApp::createFramebuffers() {
    swapchainFramebuffers_.resize(gpu_.output().views.size());
    for (std::size_t index = 0; index < gpu_.output().views.size(); ++index) {
        const std::array attachments = {
            sceneColorImageViews_[index],
            materialStencil_ ? depthStencilViews_[index] : depthImageViews_[index],
            normalImageViews_[index],
            displayMaskImageViews_[index],
        };
        VkFramebufferCreateInfo createInfo{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        createInfo.renderPass = renderPass_;
        createInfo.attachmentCount = static_cast<std::uint32_t>(attachments.size());
        createInfo.pAttachments = attachments.data();
        createInfo.width = sceneRenderExtent_.width;
        createInfo.height = sceneRenderExtent_.height;
        createInfo.layers = 1;
        vkCheck(
            vkCreateFramebuffer(gpu_.info().device, &createInfo, nullptr, &swapchainFramebuffers_[index]),
            "vkCreateFramebuffer");
    }
}

void AzureRenderApp::createPostProcessFramebuffers() {
    createSpatialAntiAliasingResources();
    const std::vector<VkImageView>& targetViews = editorUiEnabled_
        ? editorViewportImageViews_
        : gpu_.output().views;
    postProcessFramebuffers_.resize(targetViews.size());
    for (std::size_t index = 0;
         index < targetViews.size();
         ++index) {
        VkFramebufferCreateInfo createInfo{
            VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        createInfo.renderPass = postProcessRenderPass_;
        createInfo.attachmentCount = 1;
        createInfo.pAttachments = &targetViews[index];
        createInfo.width = renderExtent_.width;
        createInfo.height = renderExtent_.height;
        createInfo.layers = 1;
        vkCheck(
            vkCreateFramebuffer(
                gpu_.info().device,
                &createInfo,
                nullptr,
                &postProcessFramebuffers_[index]),
            "vkCreateFramebuffer(post process)");
    }
}

void AzureRenderApp::createSpatialAntiAliasingResources(){
    if(qa_.showcase || !spatialAntiAliasing_.empty())return;
    const auto shaders=resourceLocator_.shaderDirectory().u8string();
    for(std::size_t index=0;index<gpu_.output().images.size();++index)
        spatialAntiAliasing_.push_back(std::make_unique<azurerender::SpatialAntiAliasing>(
            *rhi_,sceneRenderExtent_,shaders,postProcessRenderPass_,
            spatialUpscaling_ ? renderExtent_ : VkExtent2D{},
            effectiveRenderSettings_.antiAliasing==2,
            engineSettings_ && engineSettings_->get("render.ssaaLineFilter").get<bool>()));
}

void AzureRenderApp::createEditorUiFramebuffers() {
    if (!editorUiEnabled_) {
        return;
    }
    editorUiFramebuffers_.resize(gpu_.output().views.size());
    for (std::size_t index = 0;
         index < gpu_.output().views.size(); ++index) {
        VkFramebufferCreateInfo createInfo{
            VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        createInfo.renderPass = editorUiRenderPass_;
        createInfo.attachmentCount = 1;
        createInfo.pAttachments = &gpu_.output().views[index];
        createInfo.width = gpu_.output().extent.width;
        createInfo.height = gpu_.output().extent.height;
        createInfo.layers = 1;
        vkCheck(
            vkCreateFramebuffer(
                gpu_.info().device, &createInfo, nullptr, &editorUiFramebuffers_[index]),
            "vkCreateFramebuffer(editor UI)");
    }
}
