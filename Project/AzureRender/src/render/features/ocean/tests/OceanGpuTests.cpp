#include "render/features/ocean/FftOceanFeature.hpp"
#include "render/features/ocean/OceanSpectrum.hpp"
#include "render/features/ocean/OceanSurfaceSampler.hpp"
#include "rhi/NullRhi.hpp"
#include "OceanGridTests.hpp"
#include "scene/RenderComponentSet.hpp"
#include "scene/ShorelineComponent.hpp"
#include "OceanPropagationTests.hpp"
#include "scene/SceneDescription.hpp"
#include "support/VulkanComputeFixture.hpp"
#include "ShoreTransportTests.hpp"

#include <cfenv>
#include <complex>
#include <iostream>
#include <limits>
#include <sstream>
using namespace azurerender;
using HalfTexel=std::array<std::uint16_t,4>;

void checkOceanInputs(const char* shaders) {
    rhi::NullRhi backend;
    RenderContext context;
    context.rhi = &backend;
    context.allocator = &backend.allocator();
    context.shaderDirectory = shaders;
    FftOceanFeature feature(16);
    feature.attach(context);
    auto components = std::make_shared<scene::RenderComponentSet>();
    auto snapshot = std::make_shared<scene::SceneDescription>();
    snapshot->nodes.emplace_back().renderComponents = components;
    SceneFrameData frame;
    frame.sceneSnapshot = snapshot;
    OceanSurfaceComponent water;
    std::ostringstream errors;
    const auto record = [&](std::uint32_t requested, unsigned expected) {
        water.cascadeCount = requested;
        components->values[OceanSurfaceComponent::kTypeId] = water;
        feature.prepare(frame);
        RenderGraph graph;
        RenderGraphBlackboard board;
        std::feclearexcept(FE_ALL_EXCEPT);
        feature.declarePasses(graph, {}, context, board);
        if (std::fetestexcept(FE_DIVBYZERO | FE_INVALID | FE_OVERFLOW))
            errors << "Invalid foam arithmetic at persistence " << water.foamPersistence
                   << " and elapsed time " << frame.timeSeconds << '\n';
        const auto* waves = board.find(oceanWaves);
        if (!waves || waves->cascades != expected) {
            errors << "Unexpected FFT cascade count for " << requested << '\n';
            feature.onFrameAbandoned();
            return;
        }
        rhi::NullCommandRecorder recorder;
        for (const auto& pass : graph.passes()) {
            if (pass.name == "ocean.twiddle") continue;
            pass.recordCommands(recorder);
        }
        unsigned dispatches = 0;
        for (const auto& call : recorder.calls) {
            if (call.name != "dispatch") continue;
            ++dispatches;
            if (call.detail.substr(call.detail.rfind('x') + 1) != std::to_string(expected))
                throw std::runtime_error("FFT or mip dispatch exceeds the active cascades");
        }
        // Four evolution/integration passes and four mip levels on a 16 x 16 grid.
        if (dispatches < 8) throw std::runtime_error("Missing FFT or mip dispatch");
        feature.onFrameAbandoned();
    };
    record(0, 1);
    record(1, 1);
    record(2, 2);
    record(3, 3);
    record(4, 4);
    record(5, 4);
    record(std::numeric_limits<std::uint32_t>::max(), 4);

    water.cascadeCount = 4;
    components->values[OceanSurfaceComponent::kTypeId] = water;
    feature.prepare(frame);
    RenderGraph graph;
    RenderGraphBlackboard board;
    feature.declarePasses(graph, {}, context, board);
    feature.onFrameSubmitted(1);
    for (double elapsed : {0., 1.}) {
        frame.timeSeconds = elapsed;
        for (float lifetime : {0.F, -1.F, std::numeric_limits<float>::denorm_min(),
                               std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) {
            water.foamPersistence = lifetime;
            record(4, 4);
        }
    }
    feature.detach(context);
    if (!errors.str().empty()) throw std::runtime_error(errors.str());
}

double decodeHalf(std::uint16_t bits){
    const int exponent=(bits>>10)&31;
    if(exponent==31)throw std::runtime_error("Nonfinite normal/foam texel");
    const double magnitude=std::ldexp(double((bits&1023)+(exponent?1024:0)),exponent?exponent-25:-24);
    return bits&0x8000 ? -magnitude : magnitude;
}
void verifyMipMeans(const HalfTexel* finer,unsigned n,unsigned levels,unsigned layers){
    for(unsigned level=1;level<levels;++level){
        const unsigned side=n/2;
        const auto* coarser=finer+layers*n*n;
        for(unsigned layer=0;layer<layers;++layer)for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x){
            for(unsigned channel=0;channel<4;++channel){
                double mean=0;
                for(unsigned j=0;j<2;++j)for(unsigned i=0;i<2;++i)
                    mean+=.25*decodeHalf(finer[(layer*n+2*y+j)*n+2*x+i][channel]);
                const double actual=decodeHalf(coarser[(layer*side+y)*side+x][channel]);
                if(std::abs(actual-mean)>.0005)throw std::runtime_error("Normal mip must retain the unnormalized RGBA mean");
            }
        }
        n=side;
        finer=coarser;
    }
}
void compareDisplacements(const char* shaders,unsigned n, bool slope = false) {
    test::VulkanComputeFixture host(true); // Imported textures may have graphics readers.
    RenderContext context;context.rhi=host.backend.get();context.allocator=&host.allocator;context.shaderDirectory=shaders;
    constexpr unsigned cascades=4;
    FftOceanFeature feature(n);
    feature.attach(context);
    auto components=std::make_shared<scene::RenderComponentSet>();
    OceanSurfaceComponent authored;
    authored.cascadeCount=cascades;
    authored.patchLengthMeters=4.3F;
    authored.choppiness=1.25F;
    authored.shortWaveFadeMeters=.014F;
    ShorelineComponent shore;
    shore.beachGrade = .108F;
    if (slope) {
        authored.secondarySwellWeight = .48F;
        authored.secondaryDirectionDegrees = -57.F;
        components->values.emplace(ShorelineComponent::kTypeId, shore);
    }
    components->values.emplace(OceanSurfaceComponent::kTypeId,authored);
    auto sceneSnapshot=std::make_shared<scene::SceneDescription>();
    auto inactive = std::make_shared<scene::RenderComponentSet>();
    OceanSurfaceComponent disabled;
    disabled.enabled = false;
    inactive->values.emplace(OceanSurfaceComponent::kTypeId, disabled);
    sceneSnapshot->nodes.emplace_back().renderComponents = inactive;
    SceneFrameData frame;
    frame.timeSeconds = 2.25;
    frame.sceneSnapshot = sceneSnapshot;
    feature.prepare(frame);
    {
        RenderGraph graph;
        RenderGraphBlackboard board;
        feature.declarePasses(graph, {}, context, board);
        if (board.find(oceanWaves) || !graph.passes().empty())
            throw std::runtime_error("Disabled ocean scheduled waves");
    }
    sceneSnapshot->nodes.emplace_back().renderComponents=components;
    auto later = std::make_shared<scene::RenderComponentSet>();
    later->values.emplace(OceanSurfaceComponent::kTypeId, OceanSurfaceComponent{});
    sceneSnapshot->nodes.emplace_back().renderComponents = later;
    feature.prepare(frame);
    {
        RenderGraph graph;
        RenderGraphBlackboard board;
        feature.declarePasses(graph, {}, context, board);
        const auto* waves = board.find(oceanWaves);
        if (!waves || waves->cascades != cascades)
            throw std::runtime_error("Expected the first enabled ocean");
        feature.onFrameAbandoned();
    }
    feature.prepare(frame);
    const VkDeviceSize bytes=n*n*cascades*4*sizeof(float);
    auto output=host.allocator.createBuffer(bytes,VK_BUFFER_USAGE_TRANSFER_DST_BIT,true);
    unsigned levels=1;
    while(levels<6 && (1u<<levels)<=n) ++levels;
    std::vector<VkBufferImageCopy> normalRegions;
    VkDeviceSize normalBytes=0;
    for(unsigned level=0;level<levels;++level){
        const unsigned side=n>>level;
        VkBufferImageCopy region{};
        region.bufferOffset=normalBytes;
        region.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,level,0,cascades};
        region.imageExtent={side,side,1};
        normalRegions.push_back(region);
        normalBytes+=side*side*cascades*sizeof(HalfTexel);
    }
    auto normals=host.allocator.createBuffer(normalBytes,VK_BUFFER_USAGE_TRANSFER_DST_BIT,true);
    auto capture=[&]{
        RenderGraph graph;RenderGraphBlackboard board;
        feature.declarePasses(graph,{},context,board);
        const auto* waves=board.find(oceanWaves);
        if(!waves||waves->cascades!=cascades)throw std::runtime_error("Missing cascaded displacement");
        std::string error;
        VkCommandBuffer active{};
        const auto read=graph.addCommandPass("read-displacements",[&](auto& commands){
            VkBufferImageCopy region{};region.imageSubresource.aspectMask=VK_IMAGE_ASPECT_COLOR_BIT;
            region.imageSubresource.layerCount=cascades;region.imageExtent={n,n,1};
            vkCmdCopyImageToBuffer(active,graph.image(waves->displacement.resource),VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,output.buffer,1,&region);
            vkCmdCopyImageToBuffer(active,graph.image(waves->normalsFoam.resource),VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,normals.buffer,levels,normalRegions.data());
            commands.bufferBarrier({normals.buffer,0,normalBytes,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,
                VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_HOST_READ_BIT});
            commands.bufferBarrier({output.buffer,0,bytes,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,
                VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_HOST_READ_BIT});
        });
        graph.use(read,waves->displacement.resource,RenderGraphUsage::TransferSrc,false);
        graph.use(read,waves->normalsFoam.resource,RenderGraphUsage::TransferSrc,false);
        if(!graph.compile(error))throw std::runtime_error(error);
        host.submit([&](auto& commands,VkCommandBuffer command){active=command;graph.execute(&commands);});
        host.allocator.invalidate(output,0,bytes);
        host.allocator.invalidate(normals,0,normalBytes);
    };
    capture();
    const auto* values=static_cast<const std::array<float,4>*>(output.mapped);
    double worst=0,signal=0;
    constexpr double tau=6.2831853071795864769;
    constexpr std::array<double,4> lengths{4.3,17.9,67.3,239.};
    const auto& settings=authored;
    unsigned measured=0;
    for(unsigned layer=0;layer<cascades;++layer) {
        ocean::SpectrumConfig config;config.size=n;config.seed+=layer;config.model=ocean::SpectrumModel::TmaJonswap;
        config.patchLength=lengths[layer];
        config.shortWaveFade=settings.shortWaveFadeMeters;
        if (slope) {
            config.secondaryWeight = settings.secondarySwellWeight;
            config.secondaryAngleDegrees = settings.secondaryDirectionDegrees;
            config.directionalFloor = 12.;
        }
        // The inverse DFT uses positive spatial phase. The reference signs
        // time independently of the production propagation helper.
        const auto spectrum = ocean::OceanSpectrum(config).evolve(slope ? -frame.timeSeconds : frame.timeSeconds);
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
    host.allocator.invalidate(normals,0,normalBytes);
    const auto* normalValues=static_cast<const HalfTexel*>(normals.mapped);
    verifyMipMeans(normalValues,n,levels,cascades);
    double crestCompression=0,crestFoam=0,troughFoam=0;
    unsigned crests=0,troughs=0;
    for(unsigned layer=0;layer<cascades;++layer){
        auto index=[&](unsigned x,unsigned z){return (layer*n+z%n)*n+x%n;};
        const double invStep=.5*n/lengths[layer];
        for(unsigned z=0;z<n;++z)for(unsigned x=0;x<n;++x){
            const auto i=index(x,z);
            const double foam=decodeHalf(normalValues[i][3]);
            if(values[i][1]>0){
                const auto& left=values[index(x+n-1,z)];
                const auto& right=values[index(x+1,z)];
                const auto& back=values[index(x,z+n-1)];
                const auto& front=values[index(x,z+1)];
                const double dxx=(right[0]-left[0])*invStep, dzx=(right[2]-left[2])*invStep;
                const double dxz=(front[0]-back[0])*invStep, dzz=(front[2]-back[2])*invStep;
                crestCompression+=(1+dxx)*(1+dzz)-dxz*dzx-1;
                crestFoam+=foam;
                ++crests;
            }else if(values[i][1]<0){
                troughFoam+=foam;
                ++troughs;
            }
        }
    }
    std::vector<HalfTexel> prior(normalValues,normalValues+n*n*cascades);
    double lockError = 0.;
    if(n==256){
        ocean::OceanSurfaceSampler sampler;
        sampler.configure(authored, slope ? &shore : nullptr);
        const auto cpu=sampler.evaluateFftDisplacement(0.F,0.F,float(frame.timeSeconds),1.F);
        std::array<double,3> gpuSum{};
        for(unsigned layer=2;layer<cascades;++layer){
            const auto& texel=values[(layer*n)*n];
            for(unsigned c=0;c<3;++c)gpuSum[c]+=texel[c];
        }
        lockError=std::max({std::abs(cpu[0]-gpuSum[0]),std::abs(cpu[1]-gpuSum[1]),std::abs(cpu[2]-gpuSum[2])});
        std::cout<<"CPU/GPU sampler lock error at (0,0)="<<lockError<<" m\n";
    }
    // Disable the source and compare a second submitted frame against an
    // independent periodic backtrace, including dilution on expanding faces.
    feature.onFrameSubmitted(1);
    auto driftOnly=authored;
    driftOnly.foamCoverage=0.F;
    components->values[OceanSurfaceComponent::kTypeId]=driftOnly;
    constexpr double dt=1./30.;
    frame.timeSeconds+=dt;
    feature.prepare(frame);
    capture();
    double driftError=0.,stationaryError=0.;
    for(unsigned layer=0;layer<cascades;++layer){
        const double delta=dt*.028*authored.windSpeedMetersPerSecond*n/lengths[layer];
        for(unsigned y=0;y<n;++y)for(unsigned x=0;x<n;++x){
            const double back=x-delta;
            const int left=int(std::floor(back));
            const double f=back-left;
            const unsigned row=(layer*n+y)*n;
            auto at=[&](int i){return decodeHalf(prior[row+((i+int(n))%int(n))][3]);};
            const double retention=std::exp(-dt/authored.foamPersistence
                                        -1.4*dt*std::max(0.,double(values[row+x][3])-1.));
            const double expected=((1.-f)*at(left)+f*at(left+1))*retention;
            const double actual=decodeHalf(normalValues[row+x][3]);
            driftError=std::max(driftError,std::abs(actual-expected));
            stationaryError=std::max(stationaryError,std::abs(actual-at(x)*retention));
        }
    }
    std::cout<<"Foam transport error="<<driftError<<", stationary error="<<stationaryError<<'\n';
    if (n == 16) {
        // Each probe reads the same submitted foam, without a new foam source.
        const auto checkDecay = [&](float lifetime, double elapsed, double expected) {
            feature.onFrameAbandoned();
            driftOnly.foamPersistence = lifetime;
            components->values[OceanSurfaceComponent::kTypeId] = driftOnly;
            frame.timeSeconds = 2.25 + elapsed;
            feature.prepare(frame);
            capture();
            for (std::size_t i = 0; i < prior.size(); ++i) {
                const double retained = decodeHalf(prior[i][3]) * expected;
                if (std::abs(decodeHalf(normalValues[i][3]) - retained) > .002)
                    throw std::runtime_error("Unexpected foam lifetime response");
            }
        };
        for (float invalid : {0.F, -1.F, std::numeric_limits<float>::infinity(),
                              -std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()})
            checkDecay(invalid, 0., 0.);
        constexpr float tick = 0x1p-22F; // One float step at 2.25 seconds.
        checkDecay(tick, tick, std::exp(-1.));
        checkDecay(std::numeric_limits<float>::denorm_min(), 0., 1.);
        checkDecay(std::numeric_limits<float>::denorm_min(), tick, 0.);
    }
    host.allocator.destroyBuffer(normals);
    host.allocator.destroyBuffer(output);feature.detach(context);
    if(lockError>5e-4)throw std::runtime_error("CPU OceanSurfaceSampler diverged from GPU FFT displacement");
    if(driftError>.002 || (n==256 && stationaryError<.01))
        throw std::runtime_error("Ocean foam must follow material-space drift and decay");
    std::cout<<"4 cascades, "<<measured<<" displacement texels, peak="<<signal<<", max absolute DFT error="<<worst<<'\n';
    std::cout<<"Crest mean J-1="<<crestCompression/crests<<", crest/trough foam="<<crestFoam/crests<<"/"<<troughFoam/troughs<<'\n';
    if(!(crests && troughs && crestCompression<0 && crestFoam/crests>troughFoam/troughs))
        throw std::runtime_error("Wave crests must compress horizontally and carry more foam than troughs");
    if(signal<.01||worst>3e-4||host.errors.load()||host.allocator.statistics().liveBuffers||host.allocator.statistics().liveImages)
        throw std::runtime_error("Ocean GPU/DFT validation failed");
}
int main(int argc,char** argv) try {
    if(argc!=2)throw std::invalid_argument("Expected shader directory");
    checkOceanInputs(argv[1]);
    test::checkOceanGrid(argv[1]);
    test::verifyOceanPropagation();
    test::verifyShoreTransport(argv[1]);
    compareDisplacements(argv[1],16);
    compareDisplacements(argv[1],256);
    compareDisplacements(argv[1],16,true);
    compareDisplacements(argv[1],256,true);
    return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
