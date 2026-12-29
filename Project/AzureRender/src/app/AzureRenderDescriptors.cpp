#include "AzureRenderApp.hpp"
#include "foundation/SettingRegistry.hpp"
#include "AzureRenderInternal.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "resources/BinaryFile.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

using namespace azurerender::internal;


void AzureRenderApp::createPostProcessDescriptorSetLayout() {
    VkDescriptorSetLayoutBinding normalBinding{};
    normalBinding.binding = 0;
    normalBinding.descriptorType =
        VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    normalBinding.descriptorCount = 1;
    normalBinding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutBinding depthBinding = normalBinding;
    depthBinding.binding = 1;
    VkDescriptorSetLayoutBinding shadowBinding = normalBinding;
    shadowBinding.binding = 2;
    VkDescriptorSetLayoutBinding sceneColorBinding = normalBinding;
    sceneColorBinding.binding = 3;
    VkDescriptorSetLayoutBinding gridBinding=normalBinding;
    gridBinding.binding=4;gridBinding.descriptorType=VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    VkDescriptorSetLayoutBinding lutBinding=normalBinding;lutBinding.binding=5;
    VkDescriptorSetLayoutBinding displayMaskBinding=normalBinding;displayMaskBinding.binding=6;
    VkDescriptorSetLayoutBinding historyDisplay0Binding=normalBinding;historyDisplay0Binding.binding=7;
    VkDescriptorSetLayoutBinding historyDisplay1Binding=normalBinding;historyDisplay1Binding.binding=8;
    auto bloomBinding = normalBinding;
    bloomBinding.binding = 9;
    const std::array bindings = {
        normalBinding,
        depthBinding,
        shadowBinding,
        sceneColorBinding,
        gridBinding,
        lutBinding,
        displayMaskBinding,
        historyDisplay0Binding,historyDisplay1Binding,bloomBinding,
    };
    VkDescriptorSetLayoutCreateInfo layoutInfo{
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    layoutInfo.bindingCount =
        static_cast<std::uint32_t>(bindings.size());
    layoutInfo.pBindings = bindings.data();
    vkCheck(
        vkCreateDescriptorSetLayout(
            gpu_.info().device,
            &layoutInfo,
            nullptr,
            &postProcessDescriptorSetLayout_),
        "vkCreateDescriptorSetLayout(post process)");

    VkSamplerCreateInfo samplerInfo{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    samplerInfo.magFilter = VK_FILTER_NEAREST;
    samplerInfo.minFilter = VK_FILTER_NEAREST;
    samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.maxLod = 1.0F;
    vkCheck(
        vkCreateSampler(
            gpu_.info().device,
            &samplerInfo,
            nullptr,
            &screenAttachmentSampler_),
        "vkCreateSampler(screen attachments)");
}




void AzureRenderApp::createBloomPyramid() {
    bloomFallback_.clear();
    bloomAppliedLevels_ = 0;
    bloomSpread_ = 0;
    if (!engineSettings_) return;
    const unsigned levels = engineSettings_->get("render.bloomPyramidLevels").get<unsigned>();
    if (!levels) return;
    if (!gpu_.info().computeShaderSupported || !gpu_.info().rgba16fStorageImageSupported) {
        bloomFallback_ = "compute-format";
        return;
    }
    const auto budget = engineSettings_->get("render.bloomBudgetMiB").get<unsigned>() * 1024ULL * 1024ULL;
    const auto spread = engineSettings_->get("render.bloomSpread").get<float>();
    try {
        const auto code = azurerender::readBinaryFile((resourceLocator_.shaderDirectory() / "bloom_downsample.comp.spv").u8string());
        bloomPyramid_ = std::make_unique<azurerender::BloomPyramid>(
            *rhi_, sceneRenderExtent_, levels, budget, sceneTargets_->colorViews(), code,
            engineSettings_->get("render.bloomWide").get<bool>());
        bloomSpread_ = static_cast<unsigned>(spread * 255.F + .5F);
    } catch (const std::exception& e) {
        bloomFallback_ = e.what();
        azurerender::RuntimeDiagnostics::instance().info("render", "Bloom pyramid unavailable: " + bloomFallback_);
    }
}

void AzureRenderApp::createPostProcessDescriptorSets() {
    synchronizeColorGradingLut(renderSettings_);
    createBloomPyramid();
    // Keep immutable bindings for both volume states. Switching between them
    // at draw time cannot invalidate a descriptor used by an earlier frame.
    const auto imageCount = static_cast<std::uint32_t>(gpu_.output().images.size());
    const auto descriptorCount = imageCount * (bloomPyramid_ ? 2U : 1U);
    VkDescriptorPoolSize poolSize{};
    poolSize.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    poolSize.descriptorCount = descriptorCount * 9;
    VkDescriptorPoolCreateInfo poolInfo{
        VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    const std::array poolSizes{poolSize,VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,descriptorCount}};
    poolInfo.poolSizeCount = static_cast<std::uint32_t>(poolSizes.size());
    poolInfo.pPoolSizes = poolSizes.data();
    poolInfo.maxSets = descriptorCount;
    vkCheck(
        vkCreateDescriptorPool(
            gpu_.info().device,
            &poolInfo,
            nullptr,
            &postProcessDescriptorPool_),
        "vkCreateDescriptorPool(post process)");

    const std::vector<VkDescriptorSetLayout> layouts(
        descriptorCount,
        postProcessDescriptorSetLayout_);
    VkDescriptorSetAllocateInfo allocateInfo{
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    allocateInfo.descriptorPool = postProcessDescriptorPool_;
    allocateInfo.descriptorSetCount = descriptorCount;
    allocateInfo.pSetLayouts = layouts.data();
    postProcessDescriptorSets_.resize(descriptorCount);
    vkCheck(
        vkAllocateDescriptorSets(
            gpu_.info().device,
            &allocateInfo,
            postProcessDescriptorSets_.data()),
        "vkAllocateDescriptorSets(post process)");

    groundGridUniforms_.resize(imageCount);
    for (std::size_t index = 0; index < gpu_.output().images.size(); ++index) {
        groundGridUniforms_[index]=gpu_.allocator().createBuffer(sizeof(GroundGridUniform),VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,true);
        const VkDescriptorBufferInfo gridInfo{groundGridUniforms_[index].buffer,0,sizeof(GroundGridUniform)};
        VkDescriptorImageInfo normalInfo{};
        normalInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        normalInfo.imageView = sceneTargets_->at(index).normalView;
        normalInfo.sampler = screenAttachmentSampler_;
        VkDescriptorImageInfo depthInfo{};
        depthInfo.imageLayout =
            VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
        depthInfo.imageView = sceneTargets_->at(index).depthView;
        depthInfo.sampler = screenAttachmentSampler_;
        VkDescriptorImageInfo shadowInfo{};
        shadowInfo.imageLayout =
            VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
        shadowInfo.imageView = shadowImageView_;
        shadowInfo.sampler = shadowSampler_;
        VkDescriptorImageInfo sceneColorInfo{};
        sceneColorInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        sceneColorInfo.imageView = sceneTargets_->at(index).colorView;
        sceneColorInfo.sampler = screenAttachmentSampler_;
        const VkDescriptorImageInfo lutInfo{colorGradingLut_->sampler(),colorGradingLut_->view(),VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorImageInfo displayMaskInfo{screenAttachmentSampler_,sceneTargets_->at(index).maskView,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        std::array<VkWriteDescriptorSet, 10> writes{};
        writes[0] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        writes[0].dstSet = postProcessDescriptorSets_[index];
        writes[0].dstBinding = 0;
        writes[0].descriptorCount = 1;
        writes[0].descriptorType =
            VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[0].pImageInfo = &normalInfo;
        writes[1] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        writes[1].dstSet = postProcessDescriptorSets_[index];
        writes[1].dstBinding = 1;
        writes[1].descriptorCount = 1;
        writes[1].descriptorType =
            VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;

        writes[1].pImageInfo = &depthInfo;
        writes[2] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        writes[2].dstSet = postProcessDescriptorSets_[index];
        writes[2].dstBinding = 2;
        writes[2].descriptorCount = 1;
        writes[2].descriptorType =
            VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[2].pImageInfo = &shadowInfo;
        writes[3] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        writes[3].dstSet = postProcessDescriptorSets_[index];
        writes[3].dstBinding = 3;
        writes[3].descriptorCount = 1;
        writes[3].descriptorType =
            VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[3].pImageInfo = &sceneColorInfo;
        writes[4]={VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        writes[4].dstSet=postProcessDescriptorSets_[index];writes[4].dstBinding=4;
        writes[4].descriptorType=VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;writes[4].descriptorCount=1;writes[4].pBufferInfo=&gridInfo;
        writes[5]={VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};writes[5].dstSet=postProcessDescriptorSets_[index];writes[5].dstBinding=5;
        writes[5].descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;writes[5].descriptorCount=1;writes[5].pImageInfo=&lutInfo;
        writes[6]={VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};writes[6].dstSet=postProcessDescriptorSets_[index];writes[6].dstBinding=6;
        writes[6].descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;writes[6].descriptorCount=1;writes[6].pImageInfo=&displayMaskInfo;
        for(unsigned i=7;i<9;++i){writes[i]=writes[6];writes[i].dstBinding=i;}
        writes[9] = writes[3];
        writes[9].dstBinding = 9;
        vkUpdateDescriptorSets(
            gpu_.info().device,
            static_cast<std::uint32_t>(writes.size()),
            writes.data(),
            0,
            nullptr);
        if (bloomPyramid_) {
            const VkDescriptorImageInfo image{bloomPyramid_->sampler(), bloomPyramid_->view(static_cast<unsigned>(index)),
                                              VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            for (auto& write : writes) write.dstSet = postProcessDescriptorSets_[imageCount + index];
            writes[9].pImageInfo = &image;
            vkUpdateDescriptorSets(gpu_.info().device, static_cast<unsigned>(writes.size()), writes.data(), 0, nullptr);
        }
    }
}

void AzureRenderApp::updateTemporalDisplayDescriptors(){
    for(std::size_t index=0;index<postProcessDescriptorSets_.size();++index){
        std::array<VkDescriptorImageInfo,2> images{};std::array<VkWriteDescriptorSet,2> writes{};
        for(unsigned history=0;history<2;++history){
            images[history]={screenAttachmentSampler_,temporalReconstruction_&&temporalReconstruction_->hasDisplayMask()
                ?temporalReconstruction_->displayMaskView(history):sceneTargets_->at(index % sceneTargets_->size()).maskView,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            writes[history]={VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};writes[history].dstSet=postProcessDescriptorSets_[index];
            writes[history].dstBinding=7+history;writes[history].descriptorCount=1;writes[history].descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[history].pImageInfo=&images[history];
        }
        vkUpdateDescriptorSets(gpu_.info().device,2,writes.data(),0,nullptr);
    }
}

void AzureRenderApp::synchronizeColorGradingLut(const azurerender::RenderSettings& settings){
    const auto& binding=settings.grade.lut;
    const auto path=binding.resolvedAsset.empty()?std::filesystem::u8path(binding.asset):binding.resolvedAsset;
    std::string key="identity";
    if(!binding.asset.empty()){
        key=path.generic_u8string()+":"+binding.resourceFingerprint+":"+std::to_string(std::filesystem::file_size(path))
            +":"+std::to_string(std::filesystem::last_write_time(path).time_since_epoch().count());
    }
    if(colorGradingLut_&&colorGradingLutKey_==key)return;
    const auto lut=binding.asset.empty()?azurerender::makeIdentityColorGradingLut():azurerender::loadColorGradingLut(path);
    // A settings change is a load boundary: descriptors and immutable image are replaced only after completion.
    vkCheck(vkDeviceWaitIdle(gpu_.info().device),"vkDeviceWaitIdle(color grading LUT reload)");
    auto candidate=std::make_unique<azurerender::ColorGradingLutGpu>(*rhi_,lut,binding.asset.empty()
        ?azurerender::ColorGradingLutUpload::IdentityPlaceholder:azurerender::ColorGradingLutUpload::Float32);
    for(const auto set:postProcessDescriptorSets_)
        rhi_->writeDescriptorImage({set,5,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,candidate->view(),candidate->sampler(),VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
    colorGradingLut_=std::move(candidate);colorGradingLutKey_=std::move(key);
}
