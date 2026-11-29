#include "render/features/volumetric_clouds/VolumetricCloudsFeature.hpp"
#include "render/features/volumetric_clouds/CloudMedium.hpp"
#include "support/VulkanComputeFixture.hpp"
#include <iostream>

using namespace azurerender;
namespace {
float halfValue(std::uint16_t bits) {
    const int exponent=(bits>>10)&31;
    const int fraction=bits&1023;
    return std::ldexp(static_cast<float>(exponent?fraction+1024:fraction),exponent?exponent-25:-24);
}
float noise(const std::uint16_t* volume,int n,std::array<double,3> p,int channel=0,bool twoDimensional=false) {
    std::array<int,3> base{};std::array<double,3> weight{};
    for(unsigned j=0;j<3;++j){double x=(j==2 && twoDimensional)?0.:p[j]*n-.5;base[j]=int(std::floor(x));weight[j]=x-base[j];}
    double result=0;
    for(int i=0;i<8;++i){
        double w=1;unsigned index=0;
        for(int j=2;j>=0;--j){
            int bit=(i>>j)&1;index=index*n+((twoDimensional && j==2)?0:((base[j]+bit)%n+n)%n);
            w*=bit?weight[j]:1-weight[j];
        }
        result+=w*halfValue(volume[4*index+channel]);
    }
    return static_cast<float>(result);
}
double smooth(double a,double b,double x){double t=std::clamp((x-a)/(b-a),0.,1.);return t*t*(3.-2.*t);}
}
int main(int argc,char** argv) try {
    if(argc!=2)throw std::invalid_argument("Expected shader directory");
    test::VulkanComputeFixture host;
    RenderContext ctx;ctx.rhi=host.backend.get();ctx.allocator=&host.allocator;ctx.shaderDirectory=argv[1];ctx.renderExtent={64,64};
    VolumetricCloudsFeature feature;feature.attach(ctx);
    SceneFrameData frame;frame.camera.view.position={0,4,18};frame.camera.view.target={0,4,0};feature.prepare(frame);
    RenderGraph graph;RenderGraphBlackboard board;board.publish(environmentSun,EnvironmentSun{{0,1,0},{1,1,1}});
    feature.declarePasses(graph,{},ctx,board);
    auto fields=board.find(cloudNoiseVolumes);auto shadow=board.find(cloudGroundShadow);
    if(!fields||!shadow)throw std::runtime_error("Cloud outputs missing");
    if(fields->shape.extent.width!=128 || fields->detail.extent.width!=64)
        throw std::runtime_error("Cloud noise volumes must preserve the authored detail frequencies");
    std::array<FeatureImageBinding,4> images{fields->shape,fields->detail,*shadow,fields->weather};
    struct ReadbackBuffers {
        rhi::IGpuAllocator& allocator;
        std::array<rhi::GpuBuffer,4> buffers{};
        ~ReadbackBuffers(){for(auto& buffer:buffers)if(buffer.buffer)allocator.destroyBuffer(buffer);}
    } readbacks{host.allocator};
    auto& outputs=readbacks.buffers;
    VkCommandBuffer active{};
    for(unsigned i=0;i<images.size();++i){
        auto e=images[i].extent;auto bytes=VkDeviceSize(e.width)*e.height*e.depth*8;
        outputs[i]=host.allocator.createBuffer(bytes,VK_BUFFER_USAGE_TRANSFER_DST_BIT,true);
        auto pass=graph.addCommandPass("read-cloud-field",[&,i,e,bytes](auto& cmd){
            VkBufferImageCopy r{};r.imageExtent=e;r.imageSubresource.aspectMask=VK_IMAGE_ASPECT_COLOR_BIT;r.imageSubresource.layerCount=1;
            vkCmdCopyImageToBuffer(active,graph.image(images[i].resource),VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,outputs[i].buffer,1,&r);
            cmd.bufferBarrier({outputs[i].buffer,0,bytes,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_HOST_READ_BIT});
        });
        graph.use(pass,images[i].resource,RenderGraphUsage::TransferSrc,false);
    }
    std::string error;if(!graph.compile(error))throw std::runtime_error(error);
    host.submit([&](auto& cmd,VkCommandBuffer h){active=h;graph.execute(&cmd);});
    for(auto& buf:outputs)host.allocator.invalidate(buf,0,buf.size);
    auto values=[&](unsigned i){return static_cast<const std::uint16_t*>(outputs[i].mapped);};
    VolumetricCloudComponent c;double worst=0,minT=1,maxT=0;unsigned rays=0;
    for(int y=3;y<128;y+=8)for(int x=3;x<128;x+=8){
        const double X=((x+.5)/128-.5)*shadow->spanMeters,Z=((y+.5)/128-.5)*shadow->spanMeters;
        const double r=c.planetRadiusMeters;
        auto atHeight=[&](double h){return std::sqrt((r+h)*(r+h)-X*X-Z*Z)-r;};
        double begin=atHeight(c.baseAltitudeMeters),end=atHeight(c.baseAltitudeMeters+c.layerThicknessMeters);
        std::vector<float> samples(49);
        for(int i=0;i<49;++i){
            double Y=begin+(end-begin)*i/48.;
            double h=(std::hypot(r+Y,std::hypot(X,Z))-r-c.baseAltitudeMeters)/c.layerThicknessMeters;
            const double px=X-c.windSpeedMetersPerSecond*h*c.altitudeDistortion*80.;
            std::array<double,3> weatherUV{px/32000.+.37,Z/32000.+.37,0.};
            const double cover=noise(values(3),256,weatherUV,0,true);
            const double dome=noise(values(3),256,weatherUV,2,true);
            const double top=(.50+.50*noise(values(3),256,weatherUV,1,true))*(.22+.78*dome);
            const double envelope=smooth(0.,.10,h)*(1.-smooth(top*.55,top,h));
            const double shape=noise(values(0),128,{px/5100.,Y*.68/5100.,Z/5100.});
            const double threshold=std::clamp(.84-.40*c.coverage+.68*(.53-cover),.08,.91);
            const double base=std::clamp((shape*envelope*(.52+.60*dome)-threshold)/(1.-threshold),0.,1.);
            const std::array<double,3> uv{px/710.,Y/710.,Z/710.};
            const double detail=.55*noise(values(1),64,uv,0)+.30*noise(values(1),64,uv,1)+.15*noise(values(1),64,uv,2);
            const double erosion=(1.-detail)*(.22+.13*h);
            samples[i]=float(std::clamp((base-erosion)/(1.-erosion)*c.densityMultiplier*2.8,0.,1.));
        }
        clouds::MarchSettings settings;settings.extinction=c.extinctionPerMeter;settings.maxSteps=24;settings.stepLength=1;
        auto ref=clouds::march(clouds::DensityGrid({1,49,1},std::move(samples)),
            {{-1,float(begin),-1},{1,float(end),1}},{{0,0,0},{0,1,0}},settings);
        double actual=halfValue(values(2)[4*(128*y+x)]);
        worst=std::max(worst,std::abs(actual-ref.transmittance));minT=std::min(minT,actual);maxT=std::max(maxT,actual);++rays;
    }
    feature.detach(ctx);
    std::cout<<rays<<" vertical cloud shadow rays, T range "<<minT<<".."<<maxT<<", max absolute CPU error "<<worst<<'\n';
    if(worst>.012||maxT-minT<.12||host.errors.load())throw std::runtime_error("Cloud transport mismatch");
    return 0;
} catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
