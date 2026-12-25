#include "render/features/FeatureGpuResources.hpp"
#include "render/features/water/BlueNoise.hpp"
#include "scene/WaterMediumComponent.hpp"
#include "support/VulkanComputeFixture.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iostream>

namespace {
using namespace azurerender;
using Vec = std::array<float,4>;
struct Ray { Vec start, end, region, radii, absorption, scatter, lamp{}, axis{}; };
struct Result { Vec transmission, optical, shaft, caustic; };

constexpr double pi=3.14159265358979323846;
void checkCaustics(const Result* results) {
    constexpr double expected[]={1.,1.34*.82+.15*.12,.03,3.};
    for(unsigned test=0;test<4;++test) {
        double mass=0,wide=0;
        float peak=0,broad=0;
        for(unsigned i=0;i<64;++i) {
            const auto& v=results[test*64+i].caustic;
            if (!std::all_of(v.begin(),v.end(),[](float x){return std::isfinite(x) && x>=0;}) ||
                std::abs(v[0]-expected[test])>1.e-5 || std::abs(v[2]-.67) > 1.e-5)
                throw std::runtime_error("Projected surface area or uniform light field mismatch");
            mass+=v[1];wide+=v[3];
            peak=std::max(peak,v[1]);broad=std::max(broad,v[3]);
        }
        if (std::abs(mass-8.)>1.e-5 || std::abs(wide-8.)>1.e-5 || peak<=broad || peak>=8.F)
            throw std::runtime_error("Filtering changed the energy of a folded caustic");
    }
    std::cout<<"Caustic area, fold, edge and constant-field checks passed on 256 samples\n";
}

void checkNoise() {
    const auto& ranks=water::blueNoise();
    auto sorted=ranks;
    std::sort(sorted.begin(),sorted.end());
    for (unsigned i=0;i<sorted.size();++i)
        if (sorted[i]!=i) throw std::runtime_error("Missing blue-noise rank");
    double low=0;
    int bins=0;
    for (int v=0;v<=8;++v) for (int u=-8;u<=8;++u) {
        if (u*u+v*v==0 || u*u+v*v>64) continue;
        double x=0,y=0;
        for (int i=0;i<4096;++i) {
            const double phi=(u*(i%64)+v*(i/64))*2.*pi/64.;
            const double value=(double(ranks[i])-2047.5)/4096.;
            x+=value*std::cos(phi);
            y+=value*std::sin(phi);
        }
        low+=(x*x+y*y)*12./4096.;
        ++bins;
    }
    if (low/bins>.03) throw std::runtime_error("Excess low-frequency jitter");
    std::cout<<"Blue-noise low-frequency power / white = "<<low/bins<<'\n';
}

// Brute-force reference with no clipping or quadratic roots.
bool checkShaft(const Ray& c,const Result& result,unsigned index) {
    double length=0;
    for (int k=0;k<3;++k) length+=std::pow(double(c.end[k])-c.start[k],2);
    length=std::sqrt(length);
    double cosine=0;
    for (int k=0;k<3;++k)
        cosine+=c.axis[k]*(length>1e-8 ? (double(c.end[k])-c.start[k])/length : double(k==0));
    constexpr unsigned steps=16384;
    unsigned hits=0;
    double center=0;
    for (unsigned j=0;j<steps;++j) {
        double d2=0,axial=0;
        for (int k=0;k<3;++k) {
            const double p=double(c.start[k])-c.lamp[k]+(double(c.end[k])-c.start[k])*(j+.5)/steps;
            d2+=p*p;
            axial+=p*c.axis[k];
        }
        if (d2<c.lamp[3]*c.lamp[3] && axial>=std::sqrt(d2)*c.axis[3]) {
            ++hits;
            center+=length*(j+.5)/steps;
        }
    }
    const double g=c.radii[3];
    const double phase=(1.-g*g)/(4.*pi*std::pow(1.+g*g-2.*g*cosine,1.5));
    const double falloff=std::pow(std::clamp((cosine-c.axis[3])/std::min(.08,1.-c.axis[3]),0.,1.),2);
    const double tolerance=length*2./steps+.00005;
    const auto& s=result.shaft;
    if (!std::all_of(s.begin(),s.end(),[](float v){return std::isfinite(v);}) ||
        std::abs(s[0]-length*hits/steps)>tolerance ||
        (hits>1 && std::abs(s[1]-center/hits)>tolerance) ||
        std::abs(s[2]-phase)>.00002*(1.+phase) || std::abs(s[3]-falloff)>.00002)
        throw std::runtime_error("Spotlight mismatch on ray "+std::to_string(index)+
                                 ", length "+std::to_string(s[0])+" vs "+std::to_string(length*hits/steps));
    return hits>0;
}

// Integrate density independently by midpoint quadrature, including
// truncated segments which start or end inside the ellipsoid.
std::array<double,2> integrate(const Ray& ray) {
    double length=0;
    for (int k=0;k<3;++k) length+=std::pow(double(ray.end[k])-ray.start[k],2);
    constexpr int steps=8192;
    std::array<double,2> mass{};
    for (int j=0;j<steps;++j) {
        double radius2=0;
        for (int k=0;k<3;++k) {
            const double value=ray.start[k]+(double(ray.end[k])-ray.start[k])*(j+.5)/steps;
            if (k==1) mass[0]+=std::exp((ray.end[3]-value)*ray.start[3]);
            radius2+=std::pow((value-ray.region[k])/ray.radii[k],2);
        }
        mass[1]+=ray.region[3]*std::pow(std::max(0.,1.-radius2),2);
    }
    for (auto& v : mass) v*=std::sqrt(length)/steps;
    return mass;
}

double reflectance(double cosine,double ratio) {
    if (ratio==1) return 0;
    const double theta=std::acos(cosine), s=ratio*std::sin(theta);
    if (s>=1.) return 1.;
    if (cosine==1.) return std::pow((1.-ratio)/(1.+ratio),2);
    const double beta=std::asin(s);
    return .5*(std::pow(std::sin(theta-beta)/std::sin(theta+beta),2)
              +std::pow(std::tan(theta-beta)/std::tan(theta+beta),2));
}
}

int main(int argc,char** argv) try {
    if (argc!=2) throw std::invalid_argument("Expected shader directory");
    checkNoise();
    constexpr unsigned count=256;
    std::array<Ray,count> cases;
    WaterMediumComponent water;
    for (unsigned i=0;i<count;++i) {
        auto& c=cases[i];
        const float height=float(i%15)*.2F-1.4F;
        c={{-3.F,height,0.F,float(i%4)*.14F},{float(i%11)*.67F-2.7F,1.F-height,.5F,.1F},
           {0.F,0.F,0.F,.85F},{1.7F,1.3F,1.1F,0.F},{},{}};
        std::copy_n(water.absorptionPerMeter.begin(),3,c.absorption.begin());
        std::copy_n(water.scatteringPerMeter.begin(),3,c.scatter.begin());
        if (i<4) {
            constexpr float lengths[]={2.F,7.F,15.F,0.F};
            c.start={};
            c.end={lengths[i],0,0,0};
            c.region[3]=0.F;
        } else if (i==4) {
            c.absorption=c.scatter=Vec{};
        } else if (i%7==0) {
            c.end[1]=c.start[1]+1e-5F;
        }
        if (i%3==0) for (int k=0;k<3;++k) std::swap(c.start[k],c.end[k]);
        c.absorption[3]=float(i%128)/127.F;
        c.scatter[3]=i<128 ? water.refractiveIndex : (i==255 ? 1.F : 1.F/water.refractiveIndex);
        c.lamp={-1.8F,float(i%5)*.5F-1.F,.25F,1.1F+float(i%9)*.6F};
        const float angle=float(int(i%17)-8)*.17F;
        c.axis={std::cos(angle),std::sin(angle),0.F,.35F+.07F*float(i%9)};
        c.radii[3]=float(int(i%7)-3)*.25F;
        if (i<4) {
            c.axis={1.F,0.F,0.F,.9F};
            c.lamp={1.F,0.F,0.F,5.F};
        }
    }
    test::VulkanComputeFixture host;
    double worst=0;
    unsigned hits=0;
    {
        FeatureBuffer input(host.allocator,sizeof(cases),true),output(host.allocator,count*sizeof(Result),true);
        auto& gpu=*host.backend;
        constexpr auto cs=VK_SHADER_STAGE_COMPUTE_BIT;
        FeatureBindings bindings(gpu,{{0,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,cs},
                                      {1,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,cs}},1,{});
        bindings.buffer(0,0,input.value());
        bindings.buffer(0,1,output.value());
        FeatureComputeKernel kernel(gpu,std::string(argv[1])+"/probes/water_transport_probe.comp.spv",bindings.layout(),1);
        std::memcpy(input.value().mapped,cases.data(),sizeof(cases));
        host.allocator.flush(input.value(),0,sizeof(cases));
        host.submit([&](auto& cmd,VkCommandBuffer) {
            kernel.dispatchNoPush(cmd,0,bindings.set(0),count/64,1);
            cmd.bufferBarrier({output.value().buffer,0,output.value().size,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                               VK_PIPELINE_STAGE_HOST_BIT,VK_ACCESS_SHADER_WRITE_BIT,VK_ACCESS_HOST_READ_BIT});
        });
        host.allocator.invalidate(output.value(),0,output.value().size);
        const auto* image=static_cast<const Result*>(output.value().mapped);
        checkCaustics(image);
        for (unsigned i=0;i<count;++i) {
            const auto& c=cases[i];
            const auto& result=image[i];
            hits+=checkShaft(c,result,i);
            const auto compare=[&](double actual,double expected) {
                if (!std::isfinite(actual) || std::abs(actual-expected)>1e-4)
                    throw std::runtime_error("Water ray "+std::to_string(i)+": "+std::to_string(actual)+
                                             " expected "+std::to_string(expected));
                worst=std::max(worst,std::abs(actual-expected));
            };
            const auto mass=integrate(c);
            compare(result.optical[0],mass[0]);
            compare(result.optical[1],mass[1]);
            compare(result.transmission[3],reflectance(c.absorption[3],c.scatter[3]));
            for (int k=0;k<3;++k) {
                const double sigma=double(c.absorption[k])+c.scatter[k];
                const double t=std::exp(-sigma*(mass[0]+mass[1]));
                compare(result.transmission[k],t);
                if (k!=1) compare(result.optical[k==0 ? 2 : 3],sigma>0 ? (1.-t)*c.scatter[k]/sigma : 0.);
            }
            if (i<3) std::cout<<"T("<<mass[0]<<" m) = "<<result.transmission[0]<<", "
                              <<result.transmission[1]<<", "<<result.transmission[2]<<'\n';
            if (i==2 && result.transmission[0]>=.02F) throw std::runtime_error("Excess long-range red transmission");
        }
    }
    if (host.errors.load()) throw std::runtime_error("Vulkan validation errors");
    if (hits<24 || hits>count-24) throw std::runtime_error("Insufficient spotlight coverage");
    std::cout<<hits<<" clipped spotlight intervals"<<'\n';
    std::cout<<count<<" rays, maximum absolute error "<<worst<<'\n';
    return 0;
} catch (const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
