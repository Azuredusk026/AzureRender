#include "render/features/ocean/FftOceanFeature.hpp"
#include "render/features/ocean/OceanSpectrum.hpp"
#include "support/VulkanComputeFixture.hpp"

#include <complex>
#include <iostream>
using namespace azurerender;
int main(int argc,char** argv) try {
    if(argc!=2)throw std::invalid_argument("Expected shader directory");
    test::VulkanComputeFixture host;
    RenderContext context;context.rhi=host.backend.get();context.allocator=&host.allocator;context.shaderDirectory=argv[1];
    constexpr unsigned n=16,cascades=3;
    FftOceanFeature feature(n);
    feature.attach(context);
    SceneFrameData frame;frame.timeSeconds=2.25;feature.prepare(frame);
    RenderGraph graph;RenderGraphBlackboard board;
    feature.declarePasses(graph,{},context,board);
    const auto* waves=board.find(oceanWaves);
    if(!waves||waves->cascades!=cascades)throw std::runtime_error("Missing cascaded displacement");
    const VkDeviceSize bytes=n*n*cascades*4*sizeof(float);
    auto output=host.allocator.createBuffer(bytes,VK_BUFFER_USAGE_TRANSFER_DST_BIT,true);
    std::string error;
    VkCommandBuffer active{};
    const auto read=graph.addCommandPass("read-displacements",[&](auto& commands){
        VkBufferImageCopy region{};region.imageSubresource.aspectMask=VK_IMAGE_ASPECT_COLOR_BIT;
        region.imageSubresource.layerCount=cascades;region.imageExtent={n,n,1};
        vkCmdCopyImageToBuffer(active,graph.image(waves->displacement.resource),VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,output.buffer,1,&region);
        commands.bufferBarrier({output.buffer,0,bytes,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,
            VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_HOST_READ_BIT});
    });
    graph.use(read,waves->displacement.resource,RenderGraphUsage::TransferSrc,false);
    if(!graph.compile(error))throw std::runtime_error(error);
    host.submit([&](auto& commands,VkCommandBuffer command){active=command;graph.execute(&commands);});
    host.allocator.invalidate(output,0,bytes);
    const auto* values=static_cast<const std::array<float,4>*>(output.mapped);
    double worst=0,signal=0;
    constexpr double tau=6.2831853071795864769;
    for(unsigned layer=0;layer<cascades;++layer) {
        ocean::SpectrumConfig config;config.size=n;config.seed+=layer;config.model=ocean::SpectrumModel::TmaJonswap;
        config.patchLength=OceanSurfaceComponent{}.patchLengthMeters*std::pow(4.,layer);
        const auto spectrum=ocean::OceanSpectrum(config).evolve(frame.timeSeconds);
        for(unsigned z=0;z<n;++z)for(unsigned x=0;x<n;++x) {
            const auto& actual=values[(layer*n+z)*n+x];
            std::array<std::complex<double>,3> expected{};
            for(unsigned kz=0;kz<n;++kz)for(unsigned kx=0;kx<n;++kx){
                const double mode=std::hypot(int(kx)-(kx>=n/2?int(n):0),int(kz)-(kz>=n/2?int(n):0));
                if((layer+1<cascades&&mode<4)||(layer>0&&mode>=16))continue;
                const auto rotation=std::polar(1.,tau*(kx*x+kz*z)/n)/double(n*n);
                for(unsigned c=0;c<3;++c)expected[c]+=rotation*spectrum[kz*n+kx][c];
            }
            for(unsigned c=0;c<3;++c){
                if(!std::isfinite(actual[c]))throw std::runtime_error("Nonfinite ocean texel");
                worst=std::max(worst,std::abs(expected[c].real()-actual[c]));
                signal=std::max(signal,std::abs(expected[c].real()));
            }
        }
    }
    host.allocator.destroyBuffer(output);feature.detach(context);
    std::cout<<"3 cascades, "<<n*n*cascades<<" displacement texels, peak="<<signal<<", max absolute DFT error="<<worst<<'\n';
    if(signal<.01||worst>3e-4||host.errors.load()||host.allocator.statistics().liveBuffers)
        throw std::runtime_error("Ocean GPU/DFT validation failed");
    return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
