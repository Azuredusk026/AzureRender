#include "render/features/ocean/FftOceanFeature.hpp"
#include "render/features/ocean/OceanSpectrum.hpp"
#include "support/VulkanComputeFixture.hpp"

#include <complex>
#include <iostream>
using namespace azurerender;
void compareDisplacements(const char* shaders,unsigned n) {
    test::VulkanComputeFixture host;
    RenderContext context;context.rhi=host.backend.get();context.allocator=&host.allocator;context.shaderDirectory=shaders;
    constexpr unsigned cascades=3;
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
    constexpr std::array<double,3> lengths{4.7,21.3,97.};
    const OceanSurfaceComponent settings;
    unsigned measured=0;
    for(unsigned layer=0;layer<cascades;++layer) {
        ocean::SpectrumConfig config;config.size=n;config.seed+=layer;config.model=ocean::SpectrumModel::TmaJonswap;
        config.patchLength=lengths[layer];
        config.shortWaveFade=settings.shortWaveFadeMeters;
        const auto spectrum=ocean::OceanSpectrum(config).evolve(frame.timeSeconds);
        // Exhaust the small grid; probe both workgroup halves and Nyquist seams at production resolution.
        const std::vector<unsigned> probes{0,1,n/2-1,n/2,n/2+1,n-1};
        for(unsigned z=0;z<n;++z)for(unsigned x=0;x<n;++x) {
            if(n>16 && (std::find(probes.begin(),probes.end(),x)==probes.end() ||
                         std::find(probes.begin(),probes.end(),z)==probes.end()))continue;
            ++measured;
            const auto& actual=values[(layer*n+z)*n+x];
            std::array<std::complex<double>,3> expected{};
            for(unsigned kz=0;kz<n;++kz)for(unsigned kx=0;kx<n;++kx){
                const double mode=std::hypot(int(kx)-(kx>=n/2?int(n):0),int(kz)-(kz>=n/2?int(n):0));
                if((layer+1<cascades&&mode<4)||(layer>0&&mode>=4.*lengths[layer]/lengths[layer-1]))continue;
                const auto rotation=std::polar(1.,tau*(kx*x+kz*z)/n)/double(n*n);
                for(unsigned c=0;c<3;++c)expected[c]+=rotation*spectrum[kz*n+kx][c];
            }
            for(unsigned c=0;c<3;++c){
                if(!std::isfinite(actual[c]))throw std::runtime_error("Nonfinite ocean texel");
                worst=std::max(worst,std::abs(expected[c].real()*(c==1?1.:settings.choppiness)-actual[c]));
                signal=std::max(signal,std::abs(expected[c].real()));
            }
        }
    }
    host.allocator.destroyBuffer(output);feature.detach(context);
    std::cout<<"3 cascades, "<<measured<<" displacement texels, peak="<<signal<<", max absolute DFT error="<<worst<<'\n';
    if(signal<.01||worst>3e-4||host.errors.load()||host.allocator.statistics().liveBuffers)
        throw std::runtime_error("Ocean GPU/DFT validation failed");
}
int main(int argc,char** argv) try {
    if(argc!=2)throw std::invalid_argument("Expected shader directory");
    compareDisplacements(argv[1],16);
    compareDisplacements(argv[1],256);
    return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
