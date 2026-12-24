#include "render/features/FeatureGpuResources.hpp"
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
struct Ray { Vec start, end, region, radii, absorption, scatter; };
struct Result { Vec transmission, optical; };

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
    }
    test::VulkanComputeFixture host;
    double worst=0;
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
        for (unsigned i=0;i<count;++i) {
            const auto& c=cases[i];
            const auto& result=image[i];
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
    std::cout<<count<<" rays, maximum absolute error "<<worst<<'\n';
    return 0;
} catch (const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
