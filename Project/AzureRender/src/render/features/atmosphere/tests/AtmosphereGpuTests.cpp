#include "render/features/atmosphere/SolarImage.hpp"
#include "scene/RenderComponentSet.hpp"
#include "render/features/atmosphere/AtmosphereFeature.hpp"
#include "render/features/atmosphere/Transmittance.hpp"
#include "extensions/ISceneRenderer.hpp"
#include "support/VulkanComputeFixture.hpp"
#include <iostream>
#include <cmath>

using namespace azurerender;
int main(int argc, char** argv) try {
    if (argc != 2) throw std::invalid_argument("Shader directory required");
    // Off-axis perspective projection must keep the flare on the solar disk.
    internal::Matrix4 lens{};
    lens[0]=1.F;lens[5]=-2.F;lens[8]=.18F;lens[9]=.07F;lens[11]=-1.F;
    const auto solar=atmosphere::projectSolarImage(lens,{.25F,.15F,-1.F},.01F,1920,1080);
    lens[12]=885.F;lens[13]=-920.F;lens[14]=3.F;
    const auto moved=atmosphere::projectSolarImage(lens,{.25F,.15F,-1.F},.01F,1920,1080);
    if(std::abs(solar.u-.535F)*1920>.01F || std::abs(solar.v-.315F)*1080>.01F ||
       moved.u!=solar.u || moved.v!=solar.v || solar.edgeWeight!=1.F ||
       atmosphere::projectSolarImage(lens,{0,0,1},.01F,1920,1080).edgeWeight!=0.F)
        throw std::runtime_error("Solar sensor projection mismatch");
    test::VulkanComputeFixture host(true); // Imported textures may have graphics readers.
    RenderContext context;
    context.rhi=host.backend.get();context.allocator=&host.allocator;context.shaderDirectory=argv[1];
    AtmosphereFeature feature;
    feature.attach(context);
    AtmosphereComponent medium;
    medium.enabled=true;
    medium.ozoneAbsorptionPerMeter={0,0,0}; // Existing reference integrates Rayleigh and Mie profiles.
    auto values=std::make_shared<scene::RenderComponentSet>();
    values->values.emplace(medium.kTypeId,medium);
    auto snapshot=std::make_shared<scene::SceneDescription>();
    snapshot->nodes.emplace_back().renderComponents=values;
    SceneFrameData frame;frame.sceneSnapshot=snapshot;
    feature.prepare(frame);
    RenderGraph graph;
    RenderGraphBlackboard board;
    feature.declarePasses(graph,{},context,board);
    const auto* data=board.find(atmosphereLighting);
    if (!data || graph.passes().size()!=4) throw std::runtime_error("Missing initial atmosphere tables");
    const auto width=data->transmittance.extent.width,height=data->transmittance.extent.height;
    const auto image=graph.image(data->transmittance.resource);
    auto readback=host.allocator.createBuffer(width*height*4*sizeof(float),VK_BUFFER_USAGE_TRANSFER_DST_BIT,true);
    const auto copy=graph.addCommandPass("read-lut",[&](auto& commands){
        commands.copyImageToBuffer(image,readback.buffer,{width,height});
        commands.bufferBarrier({readback.buffer,0,readback.size,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,
                                VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_HOST_READ_BIT});
    });
    graph.use(copy,data->transmittance.resource,RenderGraphUsage::TransferSrc,false);
    // Preserve the feature's imported layout for its next frame.
    const auto restore=graph.addPass("restore-lut");
    graph.use(restore,data->transmittance.resource,RenderGraphUsage::Storage,false);
    std::string error;
    if(!graph.compile(error)) throw std::runtime_error(error);
    host.submit([&](auto& commands,VkCommandBuffer){graph.execute(&commands);});
    host.allocator.invalidate(readback,0,readback.size);
    atmosphere::Medium reference;
    reference.rayleighMaximumAltitude=medium.rayleighMaximumAltitudeMeters;
    reference.mieMaximumAltitude=medium.mieMaximumAltitudeMeters;
    reference.atmosphereHeight=medium.atmosphereHeightMeters;
    const auto* mapped=static_cast<const float*>(readback.mapped);
    double worst=0;
    for(unsigned y=0;y<height;y+=3) for(unsigned x=0;x<width;x+=5) {
        const auto ray=atmosphere::transmittanceRay(reference,double(x)/(width-1),double(y)/(height-1));
        const auto expected=atmosphere::referenceTransmittance(reference,ray);
        for(unsigned channel=0;channel<3;channel++) {
            const auto sample=mapped[(y*width+x)*4+channel];
            if(!std::isfinite(sample)||sample<0.F||sample>1.F)throw std::runtime_error("Invalid atmosphere texel");
            worst=std::max(worst,std::abs(sample-expected.transmission[channel]));
        }
    }
    host.allocator.destroyBuffer(readback);
    feature.onFrameSubmitted(1);
    RenderGraph next;RenderGraphBlackboard nextBoard;
    feature.declarePasses(next,{},context,nextBoard);
    if(next.passes().size()!=2) throw std::runtime_error("Unchanged optical medium regenerated static LUTs");
    feature.detach(context);
    std::cout<<"Atmosphere LUT absolute error "<<worst<<" across the CPU reference ray grid\n";
    if(worst>.006||host.errors.load()||host.allocator.statistics().liveImages)throw std::runtime_error("Atmosphere GPU validation failed");
    return 0;
} catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
