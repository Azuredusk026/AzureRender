#include "render/features/ocean/GerstnerSurface.hpp"
#include "render/features/FeatureGpuResources.hpp"
#include "support/VulkanComputeFixture.hpp"
#include <cstring>
#include <iostream>
using namespace azurerender;
int main(int argc,char** argv) try {
    if(argc!=2)throw std::invalid_argument("Expected shader directory");
    constexpr unsigned count=256;
    using Point=std::array<float,4>;
    struct Input{ocean::WaveTrain waves;std::array<Point,count> points;};
    test::VulkanComputeFixture host;
    auto& rhi=*host.backend;
    FeatureBuffer input(host.allocator,sizeof(Input),true),output(host.allocator,count*sizeof(Point),true);
    FeatureBindings bindings(rhi,{{0,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT},
        {1,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT}},1,{VK_SHADER_STAGE_COMPUTE_BIT,4});
    bindings.buffer(0,0,input.value());bindings.buffer(0,1,output.value());
    FeatureComputeKernel kernel(rhi,std::string(argv[1])+"/probes/gerstner_probe.comp.spv",bindings.layout(),1);
    float worst=0,worstNormal=0;
    for(unsigned waveCount:{4u,5u,6u}){
        OceanSurfaceComponent settings;settings.swellCount=waveCount;settings.waveHeightMeters=3;settings.windDirectionDegrees=-33;
        Input samples{ ocean::makeGerstnerWaves(settings),{} };
        for(unsigned i=0;i<count;++i)samples.points[i]={float(int(i%16)-7)*4.27F,float(int(i/16)-8)*9.03F,i*.043F,.7F};
        std::memcpy(input.value().mapped,&samples,sizeof(samples));host.allocator.flush(input.value(),0,sizeof(samples));
        host.submit([&](auto& cmd,VkCommandBuffer){
            kernel.dispatch(cmd,0,bindings.set(0),0u,count/64,1);
            cmd.bufferBarrier({output.value().buffer,0,output.value().size,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_HOST_BIT,
                               VK_ACCESS_SHADER_WRITE_BIT,VK_ACCESS_HOST_READ_BIT});
        });
        host.allocator.invalidate(output.value(),0,output.value().size);
        const auto* result=static_cast<const Point*>(output.value().mapped);
        for(unsigned i=0;i<count;++i){
            auto p=samples.points[i];auto expected=ocean::sampleOceanHeightAndNormal(samples.waves,p[3],p[0],p[1],p[2]);
            for(float v:result[i])if(!std::isfinite(v))throw std::runtime_error("Nonfinite Gerstner sample");
            worst=std::max(worst,std::abs(result[i][0]-expected.height));
            for(unsigned j=0;j<3;++j)worstNormal=std::max(worstNormal,std::abs(result[i][1+j]-expected.normal[j]));
        }
    }
    std::cout<<3*count<<" buoyancy samples, max height error "<<worst<<" m, max normal error "<<worstNormal<<'\n';
    if(worst>=1e-4F||worstNormal>=1e-4F||host.errors.load())throw std::runtime_error("Gerstner device parity failed");
    return 0;
} catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
