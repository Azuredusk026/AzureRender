#include "render/features/volumetric_clouds/CloudMedium.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

using namespace azurerender::clouds;

namespace {
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void near(float actual, double expected, double tolerance, const char* message) {
    require(std::abs(actual-expected)<=tolerance, message);
}

template<class Fn>
void rejects(Fn test, const char* message) {
    try { test(); } catch (const std::invalid_argument&) { return; }
    throw std::runtime_error(message);
}

constexpr Bounds volume{{-1,2,-1},{1,6,1}};
constexpr MarchSettings settings{.7F,.37F,256,{2,1,.5F}};

void homogeneous() {
    const DensityGrid medium({1,1,1},{.35F});
    const Ray ray{{0,0,0},{0,2,0}};
    const auto result=march(medium,volume,ray,settings);
    const auto expected=std::exp(-.7*.35*4);
    near(result.transmittance,expected,2e-6,"Homogeneous optical depth differs from Beer-Lambert");
    for (unsigned channel=0;channel<3;++channel)
        near(result.radiance[channel],settings.sourceRadiance[channel]*(1-expected),2e-6,"Constant source integration differs");
    auto bounded=settings;
    bounded.maxSteps=1;
    near(march(medium,volume,ray,bounded).transmittance,expected,2e-6,"Step budget truncated the interval");
}

void clipping() {
    const DensityGrid density({1,1,1},{1});
    const auto empty=march(DensityGrid({1,1,1},{0}),volume,{{0,0,0},{0,1,0}},settings);
    require(empty.transmittance==1 && empty.radiance==Vector3{},"Zero density must preserve background exactly");
    const auto before=march(density,volume,{{0,0,0},{0,1,0},2},settings);
    require(before.transmittance==1 && before.radiance==Vector3{},"Depth at near boundary must hide the medium");
    near(march(density,volume,{{0,0,0},{0,1,0},3.25F},settings).transmittance,
         std::exp(-.7*1.25),2e-6,"Opaque depth must truncate the integration interval");
    near(march(density,volume,{{0,4,0},{0,-1,0}},settings).transmittance,
         std::exp(-.7*2),2e-6,"Origin inside the volume must begin at zero distance");
    require(march(density,volume,{{2,4,0},{0,1,0}},settings).transmittance==1,
            "Ray parallel to and outside a slab must miss");
    require(march(density,volume,{{0,0,0},{0,-1,0}},settings).transmittance==1,
            "Volume behind the camera must be clipped");
}

void volumeField() {
    const DensityGrid gradient({2,2,2},{0,.2F,.4F,.6F,.1F,.3F,.5F,.7F});
    near(gradient.sample({.25F,.5F,.75F}),.325,1e-6,"Three-dimensional trilinear sample differs");
    near(gradient.sample({1,1,1}),.7,1e-6,"Last volume texel was not sampled");
    require(gradient.sample({1.01F,.5F,.5F})==0,"Density outside the volume must vanish");
    near(march(gradient,volume,{{-.5F,0,.5F},{0,1,0}},settings).transmittance,
         std::exp(-.7*.325*4),2e-6,"Integrated linear density differs from the analytic field");
}

void invalidInputs() {
    const auto nan=std::numeric_limits<float>::quiet_NaN();
    rejects([] { DensityGrid({0,2,2},{}); },"Empty axis accepted");
    rejects([] { DensityGrid({2,2,2},{1}); },"Grid storage mismatch accepted");
    rejects([&] { DensityGrid({1,1,1},{nan}); },"Nonfinite density accepted");
    rejects([] { DensityGrid({1,1,1},{1.2F}); },"Density above one accepted");
    const DensityGrid density({1,1,1},{1});
    rejects([&] { (void)march(density,volume,{{0,0,0},{0,0,0}},settings); },"Zero ray accepted");
    rejects([&] { (void)march(density,volume,{{0,0,0},{0,1,0},-1},settings); },"Negative depth accepted");
    rejects([&] {
        auto bad=settings;
        bad.extinction=nan;
        (void)march(density,volume,{{0,0,0},{0,1,0}},bad);
    },"Nonfinite extinction accepted");
    rejects([&] { (void)march(density,{{0,0,0},{1,0,1}},{{0,0,0},{0,1,0}},settings); },"Flat bounds accepted");
}
}

int main() try {
    homogeneous();
    clipping();
    volumeField();
    invalidInputs();
    std::cout<<"PASS: homogeneous transport, zero density, depth clipping, 3D interpolation and validation\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr<<error.what()<<'\n';
    return 1;
}
